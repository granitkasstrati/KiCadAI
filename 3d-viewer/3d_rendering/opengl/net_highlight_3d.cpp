/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <kicad_gl/kiglad.h> // Must be included first

#include "net_highlight_3d.h"
#include "render_3d_opengl.h"
#include "../raytracing/accelerators/container_2d.h"
#include "../raytracing/shapes2D/triangle_2d.h"
#include "../../3d_canvas/eda_3d_canvas.h"
#include "../../3d_viewer/eda_3d_viewer_frame.h"

#include <board.h>
#include <convert_basic_shapes_to_polygon.h>
#include <exporters/fab_model/fab_drill.h>
#include <footprint.h>
#include <geometry/shape_poly_set.h>
#include <layer_range.h>
#include <lset.h>
#include <pad.h>
#include <pcb_base_frame.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_painter.h>
#include <pcb_track.h>
#include <view/view.h>
#include <zone.h>

#include <wx/log.h>
#include <wx/utils.h>

#include <algorithm>
#include <vector>


NET_HIGHLIGHT_3D::NET_HIGHLIGHT_3D( RENDER_3D_OPENGL& aRenderer ) :
        m_renderer( aRenderer )
{
}


NET_HIGHLIGHT_3D::~NET_HIGHLIGHT_3D() = default;


void NET_HIGHLIGHT_3D::clearMeshes()
{
    for( auto& [layer, ptr] : m_netLayerLists )
        ptr.reset();

    m_netLayerLists.clear();
    m_netBarrels.reset();
}


void NET_HIGHLIGHT_3D::Clear()
{
    clearMeshes();
    m_cachedBoard = nullptr;
    m_activeNetCodes.clear();
    m_meshDirty = false;
}


std::set<int> NET_HIGHLIGHT_3D::queryHighlightedNets() const
{
    std::set<int> result;

    if( !m_renderer.m_boardAdapter.m_IsBoardView || m_renderer.m_boardAdapter.m_IsPreviewer )
        return result;

    EDA_3D_VIEWER_FRAME* viewerFrame =
            m_renderer.m_canvas ? dynamic_cast<EDA_3D_VIEWER_FRAME*>( wxGetTopLevelParent( m_renderer.m_canvas ) )
                                : nullptr;

    if( viewerFrame )
    {
        PCB_BASE_FRAME* pcbFrame = viewerFrame->Parent();

        if( pcbFrame && pcbFrame->GetCanvas() && pcbFrame->GetCanvas()->GetView()
                && pcbFrame->GetCanvas()->GetView()->GetPainter() )
        {
            KIGFX::RENDER_SETTINGS* settings = pcbFrame->GetCanvas()->GetView()->GetPainter()->GetSettings();

            if( settings )
            {
                if( !settings->IsHighlightEnabled() )
                    return result;

                for( int netCode : settings->GetHighlightNetCodes() )
                {
                    if( netCode > 0 )
                        result.insert( netCode );
                }

                return result;
            }
        }
    }

    const BOARD* board = m_renderer.m_boardAdapter.GetBoard();

    if( board && board->IsHighLightNetON() )
    {
        for( int netCode : board->GetHighLightNetCodes() )
        {
            if( netCode > 0 )
                result.insert( netCode );
        }
    }

    return result;
}


bool NET_HIGHLIGHT_3D::SyncState()
{
    std::set<int>                   currentNets = queryHighlightedNets();
    const BOARD*                    currentBoard = m_renderer.m_boardAdapter.GetBoard();
    const EDA_3D_VIEWER_SETTINGS*   cfg = m_renderer.m_boardAdapter.m_Cfg;
    const bool                      showZones = cfg ? cfg->m_Render.show_zones : true;
    const bool                      copperThickness = cfg ? cfg->m_Render.opengl_copper_thickness : true;

    if( currentBoard != m_cachedBoard || currentNets != m_activeNetCodes || showZones != m_cachedShowZones
            || copperThickness != m_cachedCopperThickness )
    {
        m_cachedBoard = currentBoard;
        m_activeNetCodes = std::move( currentNets );
        m_cachedShowZones = showZones;
        m_cachedCopperThickness = copperThickness;
        clearMeshes();
        m_meshDirty = true;

        wxLogTrace( wxT( "KI_TRACE_EDA_3D_VIEWER" ),
                    wxT( "NET_HIGHLIGHT_3D::SyncState active nets=%zu first=%d" ),
                    m_activeNetCodes.size(),
                    m_activeNetCodes.empty() ? -1 : *m_activeNetCodes.begin() );
    }

    if( !m_activeNetCodes.empty() && m_meshDirty )
        EnsureMeshesBuilt();

    return !m_activeNetCodes.empty();
}


void NET_HIGHLIGHT_3D::EnsureMeshesBuilt()
{
    if( !m_meshDirty )
        return;

    if( m_activeNetCodes.empty() )
    {
        clearMeshes();
        m_meshDirty = false;
        return;
    }

    rebuildMeshes();
}


void NET_HIGHLIGHT_3D::rebuildMeshes()
{
    clearMeshes();

    BOARD_ADAPTER& adapter = m_renderer.m_boardAdapter;
    const BOARD*   board = adapter.GetBoard();

    // Wait until InitSettings() has populated layer Z coordinates and 3D unit scaling.
    if( !board || adapter.BiuTo3dUnits() <= 0.0 || !adapter.m_Cfg )
        return;

    const float unitScale = static_cast<float>( adapter.BiuTo3dUnits() );
    const int   platingThickness = adapter.GetHolePlatingThickness();
    const float platingThickness3d = static_cast<float>( platingThickness ) * unitScale;

    std::vector<const PCB_TRACK*> matchingTracks;
    std::vector<const PCB_VIA*>   matchingVias;
    std::vector<const PAD*>       matchingPads;
    std::vector<const PAD*>       npthPads;
    std::vector<const ZONE*>      matchingZones;

    for( const PCB_TRACK* track : board->Tracks() )
    {
        if( !m_activeNetCodes.contains( track->GetNetCode() ) )
            continue;

        if( track->Type() == PCB_VIA_T )
            matchingVias.push_back( static_cast<const PCB_VIA*>( track ) );
        else
            matchingTracks.push_back( track );
    }

    for( const FOOTPRINT* fp : board->Footprints() )
    {
        for( const PAD* pad : fp->Pads() )
        {
            if( pad->HasHole() && pad->GetAttribute() == PAD_ATTRIB::NPTH )
                npthPads.push_back( pad );

            if( m_activeNetCodes.contains( pad->GetNetCode() ) )
                matchingPads.push_back( pad );
        }
    }

    if( m_cachedShowZones )
    {
        for( const ZONE* zone : board->Zones() )
        {
            if( !zone->GetIsRuleArea() && zone->IsFilled() && m_activeNetCodes.contains( zone->GetNetCode() ) )
                matchingZones.push_back( zone );
        }
    }

    // Build per-copper-layer geometry across all enabled layers, including inner layers.
    for( PCB_LAYER_ID layer : board->GetEnabledLayers().CuStack() )
    {
        SHAPE_POLY_SET layerPoly;

        for( const PCB_TRACK* track : matchingTracks )
        {
            if( track->IsOnLayer( layer ) )
                track->TransformShapeToPolygon( layerPoly, layer, 0, track->GetMaxError(), ERROR_INSIDE );
        }

        for( const PCB_VIA* via : matchingVias )
        {
            if( via->IsOnLayer( layer ) && via->FlashLayer( layer ) )
                via->TransformShapeToPolygon( layerPoly, layer, 0, via->GetMaxError(), ERROR_INSIDE );
        }

        for( const PAD* pad : matchingPads )
        {
            if( pad->IsOnLayer( layer ) && pad->IsOnCopperLayer() && pad->FlashLayer( layer ) )
                pad->TransformShapeToPolygon( layerPoly, layer, 0, pad->GetMaxError(), ERROR_INSIDE );
        }

        for( const ZONE* zone : matchingZones )
        {
            if( zone->IsOnLayer( layer ) )
                zone->TransformSolidAreasShapesToPolygon( layer, layerPoly );
        }

        if( layerPoly.IsEmpty() )
            continue;

        layerPoly.Simplify();

        SHAPE_POLY_SET holePoly;

        for( const PCB_VIA* via : matchingVias )
        {
            if( !via->IsOnLayer( layer ) )
                continue;

            const bool cappedOuter = ( via->ResolveCappingMode() == CAPPING_MODE::CAPPED )
                                     && ( layer == F_Cu || layer == B_Cu );

            if( !cappedOuter && via->GetDrillValue() > 0 )
            {
                TransformCircleToPolygon( holePoly, via->GetPosition(),
                                          via->GetDrillValue() / 2 + platingThickness,
                                          via->GetMaxError(), ERROR_INSIDE );
            }
        }

        for( const PAD* pad : matchingPads )
        {
            if( pad->HasHole() )
            {
                const int inflate = ( pad->GetAttribute() != PAD_ATTRIB::NPTH ) ? platingThickness : 0;
                pad->TransformHoleToPolygon( holePoly, inflate, pad->GetMaxError(), ERROR_INSIDE );
            }
        }

        for( const PAD* npth : npthPads )
            npth->TransformHoleToPolygon( holePoly, 0, npth->GetMaxError(), ERROR_INSIDE );

        if( !holePoly.IsEmpty() )
        {
            holePoly.Simplify();
            layerPoly.BooleanSubtract( holePoly );
        }

        if( !adapter.GetBoardPoly().IsEmpty() && !adapter.m_Cfg->m_Render.show_off_board_silk )
            layerPoly.BooleanIntersection( adapter.GetBoardPoly() );

        if( layerPoly.IsEmpty() )
            continue;

        CONTAINER_2D triContainer;
        ConvertPolygonToTriangles( layerPoly, triContainer, unitScale, *board );

        if( triContainer.GetList().empty() )
            continue;

        float zTop = 0.0f;
        float zBot = 0.0f;
        m_renderer.getLayerZPos( layer, zTop, zBot );

        auto displayList = std::make_shared<TRIANGLE_DISPLAY_LIST>( triContainer.GetList().size() );

        for( const OBJECT_2D* obj : triContainer.GetList() )
        {
            const TRIANGLE_2D* tri = static_cast<const TRIANGLE_2D*>( obj );
            m_renderer.addTopAndBottomTriangles( displayList, tri->GetP1(), tri->GetP2(), tri->GetP3(), zTop, zBot );
        }

        if( m_cachedCopperThickness && layerPoly.OutlineCount() > 0 )
            displayList->AddToMiddleContours( layerPoly, zBot, zTop, unitScale, false );

        m_netLayerLists[layer] = std::make_shared<OPENGL_RENDER_LIST_DEFERRED>( displayList, 0, zBot, zTop );
    }

    // Build 3D plated barrels for vias and through-hole pads on the highlighted net(s).
    auto barrelTriangles =
            std::make_shared<TRIANGLE_DISPLAY_LIST>( ( matchingVias.size() + matchingPads.size() ) * 24 + 16 );

    const BOARD_STACKUP& stackup = board->GetStackupOrDefault();
    LSEQ                 cuStack = board->GetEnabledLayers().CuStack();

    for( const PCB_VIA* via : matchingVias )
    {
        const int drillIU = via->GetDrillValue();

        if( drillIU <= 0 )
            continue;

        const SFVEC2F      center( static_cast<float>( via->GetStart().x ) * unitScale,
                                   -static_cast<float>( via->GetStart().y ) * unitScale );
        const unsigned int nrSegments = std::max( 12u, adapter.GetCircleSegmentCount( drillIU ) );
        const float        holeInnerR = static_cast<float>( drillIU ) * 0.5f * unitScale;

        PCB_LAYER_ID topLayer = F_Cu;
        PCB_LAYER_ID bottomLayer = B_Cu;
        via->LayerPair( &topLayer, &bottomLayer );

        float zTop = 0.0f;
        float zBot = 0.0f;
        float dummy = 0.0f;
        m_renderer.getLayerZPos( topLayer, zTop, dummy );
        m_renderer.getLayerZPos( bottomLayer, dummy, zBot );

        float zTopPlated = zTop;
        float zBotPlated = zBot;

        for( const PADSTACK::DRILL_PROPS& backdrill : { via->Padstack().SecondaryDrill(),
                                                        via->Padstack().TertiaryDrill() } )
        {
            if( backdrill.start == F_Cu && backdrill.size.x > 0 )
            {
                int          depthIU = stackup.GetLayerDistance( backdrill.start, backdrill.end );
                PCB_LAYER_ID mustNotCut = FabBackdrillMustNotCut( cuStack, backdrill.start, backdrill.end );

                if( mustNotCut != UNDEFINED_LAYER )
                    depthIU += stackup.GetLayerDistance( backdrill.end, mustNotCut ) / 2;

                float zEnd = 0.0f;

                if( m_renderer.appendPostMachiningGeometry( barrelTriangles, center,
                                                            PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK,
                                                            backdrill.size.x, depthIU,
                                                            EDA_ANGLE( 118.0, DEGREES_T ), holeInnerR, zTop,
                                                            true, platingThickness3d, unitScale, &zEnd ) )
                {
                    zTopPlated = std::min( zTopPlated, zEnd );
                }
            }
            else if( backdrill.start == B_Cu && backdrill.size.x > 0 )
            {
                int          depthIU = stackup.GetLayerDistance( backdrill.end, backdrill.start );
                PCB_LAYER_ID mustNotCut = FabBackdrillMustNotCut( cuStack, backdrill.start, backdrill.end );

                if( mustNotCut != UNDEFINED_LAYER )
                    depthIU += stackup.GetLayerDistance( mustNotCut, backdrill.end ) / 2;

                float zEnd = 0.0f;

                if( m_renderer.appendPostMachiningGeometry( barrelTriangles, center,
                                                            PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK,
                                                            backdrill.size.x, depthIU,
                                                            EDA_ANGLE( 118.0, DEGREES_T ), holeInnerR, zBot,
                                                            false, platingThickness3d, unitScale, &zEnd ) )
                {
                    zBotPlated = std::max( zBotPlated, zEnd );
                }
            }
        }

        if( via->GetFrontPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERBORE
                || via->GetFrontPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK )
        {
            float zEnd = 0.0f;

            if( m_renderer.appendPostMachiningGeometry(
                        barrelTriangles, center, via->GetFrontPostMachiningMode(), via->GetFrontPostMachiningSize(),
                        via->GetFrontPostMachiningDepth(),
                        EDA_ANGLE( via->GetFrontPostMachiningAngle(), TENTHS_OF_A_DEGREE_T ), holeInnerR, zTop,
                        true, platingThickness3d, unitScale, &zEnd ) )
            {
                zTopPlated = std::min( zTopPlated, zEnd );
            }
        }

        if( via->GetBackPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERBORE
                || via->GetBackPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK )
        {
            float zEnd = 0.0f;

            if( m_renderer.appendPostMachiningGeometry(
                        barrelTriangles, center, via->GetBackPostMachiningMode(), via->GetBackPostMachiningSize(),
                        via->GetBackPostMachiningDepth(),
                        EDA_ANGLE( via->GetBackPostMachiningAngle(), TENTHS_OF_A_DEGREE_T ), holeInnerR, zBot,
                        false, platingThickness3d, unitScale, &zEnd ) )
            {
                zBotPlated = std::max( zBotPlated, zEnd );
            }
        }

        if( zTopPlated > zBotPlated )
        {
            m_renderer.generateCylinder( center, holeInnerR, holeInnerR + platingThickness3d,
                                         zTopPlated, zBotPlated, nrSegments, barrelTriangles );
        }
    }

    float padZTop = 0.0f;
    float padZBot = 0.0f;
    float padDummy = 0.0f;
    m_renderer.getLayerZPos( F_Cu, padZTop, padDummy );
    m_renderer.getLayerZPos( B_Cu, padDummy, padZBot );

    for( const PAD* pad : matchingPads )
    {
        if( !pad->HasHole() || pad->GetAttribute() == PAD_ATTRIB::NPTH )
            continue;

        if( pad->GetDrillShape() == PAD_DRILL_SHAPE::CIRCLE )
        {
            const int drillIU = pad->GetDrillSize().x;

            if( drillIU <= 0 )
                continue;

            const SFVEC2F      padCenter( static_cast<float>( pad->GetPosition().x ) * unitScale,
                                          -static_cast<float>( pad->GetPosition().y ) * unitScale );
            const unsigned int nrSegments = std::max( 12u, adapter.GetCircleSegmentCount( drillIU ) );
            const float        holeInnerR = static_cast<float>( drillIU ) * 0.5f * unitScale;

            float zTopPlated = padZTop;
            float zBotPlated = padZBot;

            if( pad->GetFrontPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERBORE
                    || pad->GetFrontPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK )
            {
                float zEnd = 0.0f;

                if( m_renderer.appendPostMachiningGeometry(
                            barrelTriangles, padCenter, pad->GetFrontPostMachiningMode(),
                            pad->GetFrontPostMachiningSize(), pad->GetFrontPostMachiningDepth(),
                            EDA_ANGLE( pad->GetFrontPostMachiningAngle(), TENTHS_OF_A_DEGREE_T ), holeInnerR,
                            padZTop, true, platingThickness3d, unitScale, &zEnd ) )
                {
                    zTopPlated = std::min( zTopPlated, zEnd );
                }
            }

            if( pad->GetBackPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERBORE
                    || pad->GetBackPostMachiningMode() == PAD_DRILL_POST_MACHINING_MODE::COUNTERSINK )
            {
                float zEnd = 0.0f;

                if( m_renderer.appendPostMachiningGeometry(
                            barrelTriangles, padCenter, pad->GetBackPostMachiningMode(),
                            pad->GetBackPostMachiningSize(), pad->GetBackPostMachiningDepth(),
                            EDA_ANGLE( pad->GetBackPostMachiningAngle(), TENTHS_OF_A_DEGREE_T ), holeInnerR,
                            padZBot, false, platingThickness3d, unitScale, &zEnd ) )
                {
                    zBotPlated = std::max( zBotPlated, zEnd );
                }
            }

            if( zTopPlated > zBotPlated )
            {
                m_renderer.generateCylinder( padCenter, holeInnerR, holeInnerR + platingThickness3d,
                                             zTopPlated, zBotPlated, nrSegments, barrelTriangles );
            }
        }
        else
        {
            SHAPE_POLY_SET slotOuter;
            SHAPE_POLY_SET slotInner;

            pad->TransformHoleToPolygon( slotOuter, platingThickness, pad->GetMaxError(), ERROR_INSIDE );
            pad->TransformHoleToPolygon( slotInner, 0, pad->GetMaxError(), ERROR_INSIDE );
            slotOuter.BooleanSubtract( slotInner );

            if( !slotOuter.IsEmpty() )
            {
                CONTAINER_2D slotContainer;
                ConvertPolygonToTriangles( slotOuter, slotContainer, unitScale, *board );

                for( const OBJECT_2D* obj : slotContainer.GetList() )
                {
                    const TRIANGLE_2D* tri = static_cast<const TRIANGLE_2D*>( obj );
                    m_renderer.addTopAndBottomTriangles( barrelTriangles, tri->GetP1(), tri->GetP2(), tri->GetP3(),
                                                         padZTop, padZBot );
                }

                if( slotOuter.OutlineCount() > 0 )
                    barrelTriangles->AddToMiddleContours( slotOuter, padZBot, padZTop, unitScale, false );
            }
        }
    }

    if( barrelTriangles->m_layer_top_triangles->GetVertexSize() > 0
            || barrelTriangles->m_layer_bot_triangles->GetVertexSize() > 0
            || barrelTriangles->m_layer_middle_contours_quads->GetVertexSize() > 0 )
    {
        m_netBarrels = std::make_shared<OPENGL_RENDER_LIST_DEFERRED>( barrelTriangles, 0, 0.0f, 0.0f );
    }

    m_meshDirty = false;

    wxLogTrace( wxT( "KI_TRACE_EDA_3D_VIEWER" ),
                wxT( "NET_HIGHLIGHT_3D::rebuildMeshes built %zu layers, barrels=%d" ),
                m_netLayerLists.size(), m_netBarrels ? 1 : 0 );
}
