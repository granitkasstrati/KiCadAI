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
#include "common_ogl/ogl_utils.h"
#include "../raytracing/accelerators/container_2d.h"
#include "../raytracing/shapes2D/triangle_2d.h"
#include "../../3d_canvas/eda_3d_canvas.h"
#include "../../3d_viewer/eda_3d_viewer_frame.h"

#include <3d_enums.h>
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

    for( auto& [layer, ptr] : m_netZoneLayerLists )
        ptr.reset();

    m_netLayerLists.clear();
    m_netZoneLayerLists.clear();
    m_netBarrels.reset();
    m_netLayerColors.clear();
    m_connectedFootprints.clear();
}


void NET_HIGHLIGHT_3D::Clear()
{
    clearMeshes();
    m_cachedBoard = nullptr;
    m_activeNetCodes.clear();
    m_meshDirty = false;
}


EDA_3D_VIEWER_FRAME* NET_HIGHLIGHT_3D::findViewerFrame() const
{
    for( wxWindow* win = m_renderer.m_canvas; win != nullptr; win = win->GetParent() )
    {
        if( EDA_3D_VIEWER_FRAME* viewer = dynamic_cast<EDA_3D_VIEWER_FRAME*>( win ) )
            return viewer;
    }

    return nullptr;
}


std::set<int> NET_HIGHLIGHT_3D::queryHighlightedNets() const
{
    std::set<int> result;

    if( !m_renderer.m_boardAdapter.m_IsBoardView || m_renderer.m_boardAdapter.m_IsPreviewer )
        return result;

    if( EDA_3D_VIEWER_FRAME* viewerFrame = findViewerFrame() )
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
            {
                matchingPads.push_back( pad );
                m_connectedFootprints.insert( fp );
            }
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
        SHAPE_POLY_SET    layerPoly;
        SHAPE_POLY_SET    zonePoly;
        const BOARD_ITEM* sampleItem = nullptr;
        const BOARD_ITEM* zoneSampleItem = nullptr;

        for( const PCB_TRACK* track : matchingTracks )
        {
            if( track->IsOnLayer( layer ) )
            {
                if( !sampleItem )
                    sampleItem = track;

                track->TransformShapeToPolygon( layerPoly, layer, 0, track->GetMaxError(), ERROR_INSIDE );
            }
        }

        for( const PCB_VIA* via : matchingVias )
        {
            if( via->IsOnLayer( layer ) && via->FlashLayer( layer ) )
            {
                if( !sampleItem )
                    sampleItem = via;

                via->TransformShapeToPolygon( layerPoly, layer, 0, via->GetMaxError(), ERROR_INSIDE );
            }
        }

        for( const PAD* pad : matchingPads )
        {
            if( pad->IsOnLayer( layer ) && pad->IsOnCopperLayer() && pad->FlashLayer( layer ) )
            {
                if( !sampleItem )
                    sampleItem = pad;

                pad->TransformShapeToPolygon( layerPoly, layer, 0, pad->GetMaxError(), ERROR_INSIDE );
            }
        }

        for( const ZONE* zone : matchingZones )
        {
            if( zone->IsOnLayer( layer ) )
            {
                if( !zoneSampleItem )
                    zoneSampleItem = zone;

                zone->TransformSolidAreasShapesToPolygon( layer, zonePoly );
            }
        }

        if( layerPoly.IsEmpty() && zonePoly.IsEmpty() )
            continue;

        if( const BOARD_ITEM* colorSample = sampleItem ? sampleItem : zoneSampleItem )
            m_netLayerColors[layer] = resolveHighlightLayerColor( colorSample, layer );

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
            holePoly.Simplify();

        float zTop = 0.0f;
        float zBot = 0.0f;
        m_renderer.getLayerZPos( layer, zTop, zBot );

        auto buildLayerRenderList =
                [&]( SHAPE_POLY_SET& aPoly, bool aTransparent ) -> std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>
                {
                    if( aPoly.IsEmpty() )
                        return nullptr;

                    aPoly.Simplify();

                    if( !holePoly.IsEmpty() )
                        aPoly.BooleanSubtract( holePoly );

                    if( !adapter.GetBoardPoly().IsEmpty() && !adapter.m_Cfg->m_Render.show_off_board_silk )
                        aPoly.BooleanIntersection( adapter.GetBoardPoly() );

                    if( aPoly.IsEmpty() )
                        return nullptr;

                    CONTAINER_2D triContainer;
                    ConvertPolygonToTriangles( aPoly, triContainer, unitScale, *board );

                    if( triContainer.GetList().empty() )
                        return nullptr;

                    auto displayList = std::make_shared<TRIANGLE_DISPLAY_LIST>( triContainer.GetList().size() );

                    for( const OBJECT_2D* obj : triContainer.GetList() )
                    {
                        const TRIANGLE_2D* tri = static_cast<const TRIANGLE_2D*>( obj );
                        m_renderer.addTopAndBottomTriangles( displayList, tri->GetP1(), tri->GetP2(), tri->GetP3(),
                                                             zTop, zBot );
                    }

                    if( m_cachedCopperThickness && aPoly.OutlineCount() > 0 )
                        displayList->AddToMiddleContours( aPoly, zBot, zTop, unitScale, false );

                    return std::make_shared<OPENGL_RENDER_LIST_DEFERRED>( displayList, 0, zBot, zTop, aTransparent );
                };

        if( auto copperList = buildLayerRenderList( layerPoly, false ) )
            m_netLayerLists[layer] = std::move( copperList );

        if( auto zoneList = buildLayerRenderList( zonePoly, true ) )
            m_netZoneLayerLists[layer] = std::move( zoneList );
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
                wxT( "NET_HIGHLIGHT_3D::rebuildMeshes built %zu layers, %zu zone layers, barrels=%d" ),
                m_netLayerLists.size(), m_netZoneLayerLists.size(), m_netBarrels ? 1 : 0 );
}


float NET_HIGHLIGHT_3D::GetFootprintOpacityScale( const FOOTPRINT* aFootprint ) const noexcept
{
    if( !IsActive() )
        return 1.0f;

    if( aFootprint && m_connectedFootprints.contains( aFootprint ) )
        return CONNECTED_FP_OPACITY_SCALE;

    return OTHER_FP_OPACITY_SCALE;
}


void NET_HIGHLIGHT_3D::ApplySetupMaterialsDimming()
{
    auto dimMat = []( SMATERIAL& aMat )
    {
        aMat.m_Ambient *= DIM_FACTOR;
        aMat.m_Diffuse *= DIM_FACTOR;
        aMat.m_Specular *= DIM_FACTOR;
    };

    dimMat( m_renderer.m_materials.m_Copper );
    dimMat( m_renderer.m_materials.m_NonPlatedCopper );
    dimMat( m_renderer.m_materials.m_Paste );
    dimMat( m_renderer.m_materials.m_Adhesive );
    dimMat( m_renderer.m_materials.m_SilkSTop );
    dimMat( m_renderer.m_materials.m_SilkSBot );
    dimMat( m_renderer.m_materials.m_EpoxyBoard );
}


void NET_HIGHLIGHT_3D::SetDimmedLayerMaterial( PCB_LAYER_ID aLayerID )
{
    BOARD_ADAPTER& adapter = m_renderer.m_boardAdapter;
    auto&          mats = m_renderer.m_materials;

    if( adapter.GetUseBoardEditorCopperLayerColors() && IsCopperLayer( aLayerID ) )
    {
        COLOR4D copperColor = adapter.m_BoardEditorColors[aLayerID];
        mats.m_Copper.m_Diffuse = SFVEC3F( copperColor.r, copperColor.g, copperColor.b ) * DIM_FACTOR;
        OglSetMaterial( mats.m_Copper, 1.0f );
        mats.m_NonPlatedCopper.m_Diffuse = mats.m_Copper.m_Diffuse;
        OglSetMaterial( mats.m_NonPlatedCopper, 1.0f );
        return;
    }

    switch( aLayerID )
    {
    case F_Mask:
    case B_Mask:
    {
        const SFVEC4F layerColor = ( aLayerID == F_Mask ) ? adapter.m_SolderMaskColorTop
                                                          : adapter.m_SolderMaskColorBot;

        mats.m_SolderMask.m_Diffuse = SFVEC3F( layerColor.r, layerColor.g, layerColor.b ) * DIM_FACTOR;
        mats.m_SolderMask.m_Transparency = 1.0f - ( layerColor.a * SOLDER_MASK_ALPHA_SCALE );
        mats.m_SolderMask.m_Ambient = mats.m_SolderMask.m_Diffuse * 0.3f;
        mats.m_SolderMask.m_Specular = mats.m_SolderMask.m_Diffuse * mats.m_SolderMask.m_Diffuse;

        OglSetMaterial( mats.m_SolderMask, 1.0f );
        break;
    }

    case B_Paste:
    case F_Paste:
        mats.m_Paste.m_Diffuse = SFVEC3F( adapter.m_SolderPasteColor.r, adapter.m_SolderPasteColor.g,
                                          adapter.m_SolderPasteColor.b ) * DIM_FACTOR;
        OglSetMaterial( mats.m_Paste, 1.0f );
        break;

    case B_SilkS:
        mats.m_SilkSBot.m_Diffuse = SFVEC3F( adapter.m_SilkScreenColorBot.r, adapter.m_SilkScreenColorBot.g,
                                             adapter.m_SilkScreenColorBot.b ) * DIM_FACTOR;
        OglSetMaterial( mats.m_SilkSBot, 1.0f );
        break;

    case F_SilkS:
        mats.m_SilkSTop.m_Diffuse = SFVEC3F( adapter.m_SilkScreenColorTop.r, adapter.m_SilkScreenColorTop.g,
                                             adapter.m_SilkScreenColorTop.b ) * DIM_FACTOR;
        OglSetMaterial( mats.m_SilkSTop, 1.0f );
        break;

    case B_Adhes:
    case F_Adhes:
        mats.m_Adhesive.m_Diffuse = SFVEC3F( adapter.m_AdhesiveColor.r, adapter.m_AdhesiveColor.g,
                                             adapter.m_AdhesiveColor.b ) * DIM_FACTOR;
        OglSetMaterial( mats.m_Adhesive, 1.0f );
        break;

    case Dwgs_User:
    case Cmts_User:
    case Eco1_User:
    case Eco2_User:
    case Edge_Cuts:
    case Margin:
    case B_CrtYd:
    case F_CrtYd:
    case B_Fab:
    case F_Fab:
    {
        switch( aLayerID )
        {
        case Dwgs_User: mats.m_Plastic.m_Diffuse = adapter.m_UserDrawingsColor; break;
        case Cmts_User: mats.m_Plastic.m_Diffuse = adapter.m_UserCommentsColor; break;
        case Eco1_User: mats.m_Plastic.m_Diffuse = adapter.m_ECO1Color;         break;
        case Eco2_User: mats.m_Plastic.m_Diffuse = adapter.m_ECO2Color;         break;
        case Edge_Cuts: mats.m_Plastic.m_Diffuse = adapter.m_UserDrawingsColor; break;
        case Margin:    mats.m_Plastic.m_Diffuse = adapter.m_UserDrawingsColor; break;
        case F_Fab:     mats.m_Plastic.m_Diffuse = adapter.m_FFabColor;         break;
        case B_Fab:     mats.m_Plastic.m_Diffuse = adapter.m_BFabColor;         break;
        case F_CrtYd:   mats.m_Plastic.m_Diffuse = adapter.m_FCourtyardColor;   break;
        case B_CrtYd:   mats.m_Plastic.m_Diffuse = adapter.m_BCourtyardColor;   break;
        default:        mats.m_Plastic.m_Diffuse = adapter.GetLayerColor( aLayerID ); break;
        }

        mats.m_Plastic.m_Diffuse *= DIM_FACTOR;
        mats.m_Plastic.m_Ambient = mats.m_Plastic.m_Diffuse * 0.05f;
        mats.m_Plastic.m_Specular = mats.m_Plastic.m_Diffuse * 0.7f;
        mats.m_Plastic.m_Shininess = 0.078125f * 128.0f;
        mats.m_Plastic.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );
        OglSetMaterial( mats.m_Plastic, 1.0f );
        break;
    }

    default:
    {
        int layer3D = MapPCBLayerTo3DLayer( aLayerID );

        if( layer3D >= LAYER_3D_USER_1 && layer3D <= LAYER_3D_USER_45 )
        {
            int userIdx = layer3D - LAYER_3D_USER_1;
            mats.m_Plastic.m_Diffuse = SFVEC3F( adapter.m_UserDefinedLayerColor[userIdx] ) * DIM_FACTOR;
            mats.m_Plastic.m_Ambient = mats.m_Plastic.m_Diffuse * 0.05f;
            mats.m_Plastic.m_Specular = mats.m_Plastic.m_Diffuse * 0.7f;
            mats.m_Plastic.m_Shininess = 0.078125f * 128.0f;
            mats.m_Plastic.m_Emissive = SFVEC3F( 0.0f, 0.0f, 0.0f );
            OglSetMaterial( mats.m_Plastic, 1.0f );
            break;
        }

        mats.m_Copper.m_Diffuse = SFVEC3F( adapter.m_CopperColor ) * DIM_FACTOR;
        OglSetMaterial( mats.m_Copper, 1.0f );
        break;
    }
    }
}


void NET_HIGHLIGHT_3D::AdjustBoardBodyMaterial()
{
    m_renderer.m_materials.m_EpoxyBoard.m_Diffuse *= DIM_FACTOR;
    m_renderer.m_materials.m_EpoxyBoard.m_Transparency =
            1.0f - ( m_renderer.m_boardAdapter.m_BoardBodyColor.a * BOARD_BODY_ALPHA_SCALE );
}


KIGFX::PCB_RENDER_SETTINGS* NET_HIGHLIGHT_3D::getPcbRenderSettings() const
{
    EDA_3D_VIEWER_FRAME* viewerFrame = findViewerFrame();

    if( !viewerFrame )
        return nullptr;

    PCB_BASE_FRAME* pcbFrame = viewerFrame->Parent();

    if( !pcbFrame || !pcbFrame->GetCanvas() || !pcbFrame->GetCanvas()->GetView()
            || !pcbFrame->GetCanvas()->GetView()->GetPainter() )
    {
        return nullptr;
    }

    return dynamic_cast<KIGFX::PCB_RENDER_SETTINGS*>( pcbFrame->GetCanvas()->GetView()->GetPainter()->GetSettings() );
}


SFVEC3F NET_HIGHLIGHT_3D::resolveHighlightLayerColor( const BOARD_ITEM* aSampleItem, PCB_LAYER_ID aLayer ) const
{
    if( KIGFX::PCB_RENDER_SETTINGS* pcbSettings = getPcbRenderSettings() )
    {
        COLOR4D bright = pcbSettings->GetColor( aSampleItem, aLayer ).Brightened( 0.20 );
        return SFVEC3F( bright.r, bright.g, bright.b );
    }

    const auto& editorColors = m_renderer.m_boardAdapter.m_BoardEditorColors;
    auto        colorIt = editorColors.find( aLayer );

    if( colorIt != editorColors.end() )
    {
        COLOR4D bright = colorIt->second.Brightened( 0.35 );
        return SFVEC3F( bright.r, bright.g, bright.b );
    }

    return SFVEC3F( 1.0f, 0.85f, 0.20f );
}


SFVEC3F NET_HIGHLIGHT_3D::getHighlightLayerColor( PCB_LAYER_ID aLayer ) const
{
    auto it = m_netLayerColors.find( aLayer );

    if( it != m_netLayerColors.end() )
        return it->second;

    return resolveHighlightLayerColor( nullptr, aLayer );
}


void NET_HIGHLIGHT_3D::Render()
{
    if( !IsActive() )
        return;

    EnsureMeshesBuilt();

    if( m_netLayerLists.empty() && m_netZoneLayerLists.empty() && !m_netBarrels )
        return;

    OglResetTextureState();
    glDisable( GL_COLOR_MATERIAL );
    glEnable( GL_LIGHTING );
    glEnable( GL_DEPTH_TEST );
    glDepthMask( GL_TRUE );
    glEnable( GL_CULL_FACE );
    glCullFace( GL_BACK );
    glEnable( GL_POLYGON_OFFSET_FILL );
    glPolygonOffset( -1.0f, -5.0f );

    if( m_netBarrels )
    {
        if( std::shared_ptr<OPENGL_RENDER_LIST> barrelList = m_netBarrels->MakeOrGet() )
        {
            const SFVEC3F barrelColor( 1.0f, 0.82f, 0.24f );
            SMATERIAL     mat;
            mat.m_Diffuse = barrelColor;
            mat.m_Ambient = barrelColor * 0.35f;
            mat.m_Specular = SFVEC3F( 0.95f, 0.92f, 0.80f );
            mat.m_Emissive = barrelColor * 0.22f;
            mat.m_Shininess = 0.45f;
            mat.m_Transparency = 0.0f;

            OglSetMaterial( mat, 1.0f );
            barrelList->DrawAll( true );
        }
    }

    auto buildLayerMaterial =
            [this]( PCB_LAYER_ID aLayer ) -> SMATERIAL
            {
                const SFVEC3F layerColor = getHighlightLayerColor( aLayer );
                SMATERIAL     mat;
                mat.m_Diffuse = layerColor;
                mat.m_Ambient = layerColor * 0.35f;
                mat.m_Specular = SFVEC3F( std::min( 1.0f, layerColor.r * 0.6f + 0.4f ),
                                          std::min( 1.0f, layerColor.g * 0.6f + 0.4f ),
                                          std::min( 1.0f, layerColor.b * 0.6f + 0.4f ) );
                mat.m_Emissive = layerColor * 0.20f;
                mat.m_Shininess = 0.35f;
                mat.m_Transparency = 0.0f;
                return mat;
            };

    for( const auto& [layer, listDef] : m_netLayerLists )
    {
        if( !listDef )
            continue;

        std::shared_ptr<OPENGL_RENDER_LIST> layerList = listDef->MakeOrGet();

        if( !layerList )
            continue;

        OglSetMaterial( buildLayerMaterial( layer ), 1.0f );
        layerList->DrawAll( m_cachedCopperThickness );
    }

    if( !m_netZoneLayerLists.empty() )
    {
        glDepthMask( GL_FALSE );

        for( const auto& [layer, zoneListDef] : m_netZoneLayerLists )
        {
            if( !zoneListDef )
                continue;

            std::shared_ptr<OPENGL_RENDER_LIST> zoneList = zoneListDef->MakeOrGet();

            if( !zoneList )
                continue;

            OglSetMaterial( buildLayerMaterial( layer ), ZONE_HIGHLIGHT_OPACITY );
            zoneList->DrawAll( m_cachedCopperThickness );
        }

        glDepthMask( GL_TRUE );
    }

    glDisable( GL_POLYGON_OFFSET_FILL );
    glPolygonOffset( 0.0f, 0.0f );
}
