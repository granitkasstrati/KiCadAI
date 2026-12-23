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

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <3d_rendering/opengl/net_highlight_3d.h>
#include <3d_rendering/opengl/render_3d_opengl.h>
#include <3d_rendering/track_ball.h>
#include <3d_viewer/eda_3d_viewer_settings.h>

#include <board.h>
#include <footprint.h>
#include <netinfo.h>
#include <pad.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <zone.h>
#include <zone_filler.h>


BOOST_AUTO_TEST_SUITE( NetHighlight3D )


BOOST_AUTO_TEST_CASE( SyncAndMeshGenerationAcrossLayersViasAndZones )
{
    auto board = std::make_unique<BOARD>();
    board->SetCopperLayerCount( 4 );

    // Add rectangular Edge.Cuts outline (0..20 mm x 0..20 mm)
    PCB_SHAPE* outline = new PCB_SHAPE( board.get(), SHAPE_T::RECTANGLE );
    outline->SetLayer( Edge_Cuts );
    outline->SetStart( VECTOR2I( 0, 0 ) );
    outline->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 20 ), pcbIUScale.mmToIU( 20 ) ) );
    outline->SetWidth( pcbIUScale.mmToIU( 0.1 ) );
    board->Add( outline );

    NETINFO_ITEM* sigNet = new NETINFO_ITEM( board.get(), wxS( "SIG" ) );
    NETINFO_ITEM* otherNet = new NETINFO_ITEM( board.get(), wxS( "OTHER" ) );
    NETINFO_ITEM* gndNet = new NETINFO_ITEM( board.get(), wxS( "GND" ) );
    board->Add( sigNet );
    board->Add( otherNet );
    board->Add( gndNet );

    // SIG routing: F.Cu track -> blind via (F.Cu..In1.Cu) -> In1.Cu track (leaves In2.Cu and B.Cu unused)
    PCB_TRACK* trkTop = new PCB_TRACK( board.get() );
    trkTop->SetLayer( F_Cu );
    trkTop->SetWidth( pcbIUScale.mmToIU( 0.25 ) );
    trkTop->SetStart( VECTOR2I( pcbIUScale.mmToIU( 2 ), pcbIUScale.mmToIU( 5 ) ) );
    trkTop->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 8 ), pcbIUScale.mmToIU( 5 ) ) );
    trkTop->SetNet( sigNet );
    board->Add( trkTop );

    PCB_VIA* viaTopToIn1 = new PCB_VIA( board.get() );
    viaTopToIn1->SetViaType( VIATYPE::BLIND );
    viaTopToIn1->SetLayerPair( F_Cu, In1_Cu );
    viaTopToIn1->SetPosition( VECTOR2I( pcbIUScale.mmToIU( 8 ), pcbIUScale.mmToIU( 5 ) ) );
    viaTopToIn1->SetWidth( F_Cu, pcbIUScale.mmToIU( 0.6 ) );
    viaTopToIn1->SetDrill( pcbIUScale.mmToIU( 0.3 ) );
    viaTopToIn1->SetNet( sigNet );
    board->Add( viaTopToIn1 );

    PCB_TRACK* trkIn1 = new PCB_TRACK( board.get() );
    trkIn1->SetLayer( In1_Cu );
    trkIn1->SetWidth( pcbIUScale.mmToIU( 0.25 ) );
    trkIn1->SetStart( VECTOR2I( pcbIUScale.mmToIU( 8 ), pcbIUScale.mmToIU( 5 ) ) );
    trkIn1->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 12 ), pcbIUScale.mmToIU( 5 ) ) );
    trkIn1->SetNet( sigNet );
    board->Add( trkIn1 );

    // OTHER routing on In2.Cu
    PCB_TRACK* trkOther = new PCB_TRACK( board.get() );
    trkOther->SetLayer( In2_Cu );
    trkOther->SetWidth( pcbIUScale.mmToIU( 0.25 ) );
    trkOther->SetStart( VECTOR2I( pcbIUScale.mmToIU( 3 ), pcbIUScale.mmToIU( 15 ) ) );
    trkOther->SetEnd( VECTOR2I( pcbIUScale.mmToIU( 10 ), pcbIUScale.mmToIU( 15 ) ) );
    trkOther->SetNet( otherNet );
    board->Add( trkOther );

    // Footprints: fpConnected has SMD pad on SIG, fpOther has SMD pad on OTHER
    FOOTPRINT* fpConnected = new FOOTPRINT( board.get() );
    board->Add( fpConnected );

    PAD* padSig = new PAD( fpConnected );
    padSig->SetAttribute( PAD_ATTRIB::SMD );
    padSig->SetLayerSet( PAD::SMDMask() );
    padSig->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( 1 ), pcbIUScale.mmToIU( 1 ) ) );
    padSig->SetPosition( VECTOR2I( pcbIUScale.mmToIU( 2 ), pcbIUScale.mmToIU( 5 ) ) );
    padSig->SetNet( sigNet );
    fpConnected->Add( padSig );

    FOOTPRINT* fpOther = new FOOTPRINT( board.get() );
    board->Add( fpOther );

    PAD* padOther = new PAD( fpOther );
    padOther->SetAttribute( PAD_ATTRIB::SMD );
    padOther->SetLayerSet( PAD::SMDMask() );
    padOther->SetSize( PADSTACK::ALL_LAYERS, VECTOR2I( pcbIUScale.mmToIU( 1 ), pcbIUScale.mmToIU( 1 ) ) );
    padOther->SetPosition( VECTOR2I( pcbIUScale.mmToIU( 15 ), pcbIUScale.mmToIU( 15 ) ) );
    padOther->SetNet( otherNet );
    fpOther->Add( padOther );

    // GND zone on In2.Cu
    ZONE* gndZone = new ZONE( board.get() );
    gndZone->SetLayer( In2_Cu );
    gndZone->SetNet( gndNet );
    gndZone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 2 ), pcbIUScale.mmToIU( 2 ) ), -1 );
    gndZone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 18 ), pcbIUScale.mmToIU( 2 ) ), -1 );
    gndZone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 18 ), pcbIUScale.mmToIU( 18 ) ), -1 );
    gndZone->AppendCorner( VECTOR2I( pcbIUScale.mmToIU( 2 ), pcbIUScale.mmToIU( 18 ) ), -1 );
    board->Add( gndZone );

    ZONE_FILLER filler( board.get(), nullptr );
    filler.Fill( board->Zones() );

    EDA_3D_VIEWER_SETTINGS cfg;
    BOARD_ADAPTER          adapter;
    adapter.m_Cfg = &cfg;
    adapter.m_IsBoardView = true;
    adapter.m_IsPreviewer = false;
    adapter.SetBoard( board.get() );
    adapter.InitSettings( nullptr, nullptr );

    TRACK_BALL       camera( 2.0f * RANGE_SCALE_3D );
    RENDER_3D_OPENGL renderer( nullptr, adapter, camera );
    NET_HIGHLIGHT_3D highlighter( renderer );

    // 1. Baseline (no highlight)
    BOOST_CHECK( !highlighter.SyncState() );
    BOOST_CHECK( !highlighter.IsActive() );
    BOOST_CHECK_CLOSE( highlighter.GetFootprintOpacityScale( fpConnected ), 1.0f, 1e-4f );

    // 2. Unconnected net (0) should not activate 3D highlight
    board->SetHighLightNet( 0 );
    board->HighLightON( true );
    BOOST_CHECK( !highlighter.SyncState() );

    // 3. Highlight SIG: F.Cu, In1.Cu + blind via barrel, NOT In2.Cu or B.Cu
    board->SetHighLightNet( sigNet->GetNetCode() );
    board->HighLightON( true );
    BOOST_REQUIRE( highlighter.SyncState() );
    BOOST_CHECK( highlighter.IsActive() );
    BOOST_CHECK( highlighter.GetLayerLists().contains( F_Cu ) );
    BOOST_CHECK( highlighter.GetLayerLists().contains( In1_Cu ) );
    BOOST_CHECK( !highlighter.GetLayerLists().contains( In2_Cu ) );
    BOOST_CHECK( !highlighter.GetLayerLists().contains( B_Cu ) );
    BOOST_CHECK( highlighter.GetBarrelList() != nullptr );
    BOOST_CHECK( highlighter.GetZoneLayerLists().empty() );
    BOOST_CHECK_CLOSE( highlighter.GetFootprintOpacityScale( fpConnected ),
                       NET_HIGHLIGHT_3D::CONNECTED_FP_OPACITY_SCALE, 1e-4f );
    BOOST_CHECK_CLOSE( highlighter.GetFootprintOpacityScale( fpOther ), NET_HIGHLIGHT_3D::OTHER_FP_OPACITY_SCALE,
                       1e-4f );

    // 4. Highlight GND: zone on In2.Cu respects show_zones toggle
    cfg.m_Render.show_zones = true;
    board->SetHighLightNet( gndNet->GetNetCode() );
    board->HighLightON( true );
    BOOST_REQUIRE( highlighter.SyncState() );
    BOOST_CHECK( highlighter.GetZoneLayerLists().contains( In2_Cu ) );

    cfg.m_Render.show_zones = false;
    BOOST_REQUIRE( highlighter.SyncState() );
    BOOST_CHECK( highlighter.GetZoneLayerLists().empty() );

    // 5. Clear highlight
    board->ResetNetHighLight();
    BOOST_CHECK( !highlighter.SyncState() );
    BOOST_CHECK( !highlighter.IsActive() );
    BOOST_CHECK( highlighter.GetLayerLists().empty() );
    BOOST_CHECK( highlighter.GetZoneLayerLists().empty() );
    BOOST_CHECK( highlighter.GetBarrelList() == nullptr );
    BOOST_CHECK_CLOSE( highlighter.GetFootprintOpacityScale( fpConnected ), 1.0f, 1e-4f );
}


BOOST_AUTO_TEST_SUITE_END()
