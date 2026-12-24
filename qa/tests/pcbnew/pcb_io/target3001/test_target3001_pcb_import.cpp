/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <qa_utils/wx_utils/unit_test_utils.h>

#include <board.h>
#include <layer_ids.h>
#include <pcb_track.h>
#include <pcbnew/pcb_io/target3001/target3001_pcb_builder.h>
#include <richio.h>

#include <map>
#include <memory>


BOOST_AUTO_TEST_SUITE( Target3001PcbImport )


BOOST_AUTO_TEST_CASE( MapsSixtyFourCopperLayersAndRejectsOverflow )
{
    TARGET3001::PROJECT project;
    project.layerFunctions.fill( static_cast<uint8_t>( TARGET3001::LAYER_FUNCTION::OTHER ) );
    project.layerFunctions[0] = static_cast<uint8_t>( TARGET3001::LAYER_FUNCTION::COPPER_BOTTOM );

    for( int layer = 1; layer <= MAX_CU_LAYERS - 2; ++layer )
        project.layerFunctions[layer] = static_cast<uint8_t>( TARGET3001::LAYER_FUNCTION::COPPER_INSIDE );

    project.layerFunctions[MAX_CU_LAYERS - 1] = static_cast<uint8_t>( TARGET3001::LAYER_FUNCTION::COPPER_TOP );

    TARGET3001::ELEMENT sigElem;
    sigElem.type = TARGET3001::ELEMENT_TYPE::SIGNAL;
    sigElem.signal = std::make_shared<TARGET3001::SIGNAL>();
    sigElem.signal->name = "SIG1";

    auto addTrack = [&]( uint8_t aLayer, int32_t aY )
    {
        TARGET3001::ELEMENT track;
        track.type = TARGET3001::ELEMENT_TYPE::LINE;
        track.base.layer = aLayer;
        track.base.status = 1;
        track.base.x = 0;
        track.base.y = aY;
        track.line.x2 = 1000000;
        track.line.y2 = aY;
        track.line.width = 200000;
        track.line.roundEnds = 1;
        sigElem.signal->tracks.push_back( track );
    };

    // Inner layers are ordered from highest index down: 63->F.Cu, 32->In31.Cu, 1->In62.Cu, 0->B.Cu.
    addTrack( 63, 1000000 );
    addTrack( 32, 2000000 );
    addTrack( 1, 3000000 );
    addTrack( 0, 4000000 );
    project.signals.push_back( sigElem );

    BOARD                  board;
    TARGET3001_PCB_BUILDER builder( &board, project, nullptr );
    builder.Build();

    BOOST_REQUIRE_EQUAL( board.GetCopperLayerCount(), MAX_CU_LAYERS );

    std::map<int, PCB_LAYER_ID> layerByY;

    for( const PCB_TRACK* track : board.Tracks() )
        layerByY[track->GetStart().y] = track->GetLayer();

    BOOST_REQUIRE_EQUAL( layerByY.size(), 4u );

    // TARGET3001_PCB_BUILDER negates Y and shifts the board onto the sheet, so compare relative Y.
    const int baseY = layerByY.begin()->first;
    BOOST_CHECK_EQUAL( layerByY.at( baseY ), B_Cu );
    BOOST_CHECK_EQUAL( layerByY.at( baseY + 1000000 ), In62_Cu );
    BOOST_CHECK_EQUAL( layerByY.at( baseY + 2000000 ), In31_Cu );
    BOOST_CHECK_EQUAL( layerByY.at( baseY + 3000000 ), F_Cu );

    project.layerFunctions[MAX_CU_LAYERS] = static_cast<uint8_t>( TARGET3001::LAYER_FUNCTION::COPPER_INSIDE );

    BOARD                  untouched;
    TARGET3001_PCB_BUILDER overflowBuilder( &untouched, project, nullptr );

    BOOST_CHECK_EXCEPTION( overflowBuilder.Build(), IO_ERROR,
                           []( const IO_ERROR& aError )
                           {
                               return aError.Problem().Contains( wxT( "65 copper layers" ) )
                                      && aError.Problem().Contains( wxT( "at most 64" ) );
                           } );
    BOOST_CHECK_EQUAL( untouched.GetCopperLayerCount(), 2 );
}


BOOST_AUTO_TEST_SUITE_END()
