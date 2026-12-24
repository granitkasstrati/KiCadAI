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
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <boost/test/unit_test.hpp>

#include <X2_gerber_attributes.h>
#include <dialogs/dialog_map_gerber_layers_to_pcb.h>
#include <export_to_pcbnew.h>
#include <gerber_file_image_list.h>

#include <wx/ffile.h>
#include <wx/filefn.h>
#include <wx/filename.h>

#include <array>
#include <string>


struct GERBER_LAYER_MAPPING_TEST_FIXTURE
{
    static PCB_LAYER_ID matchAltiumGerberExtension( const wxString& aFileName )
    {
        return DIALOG_MAP_GERBER_LAYERS_TO_PCB::matchAltiumGerberExtension( aFileName );
    }

    static PCB_LAYER_ID matchKiCadGerberFileName( const wxString& aFileName )
    {
        return DIALOG_MAP_GERBER_LAYERS_TO_PCB::matchKiCadGerberFileName( aFileName );
    }

    static PCB_LAYER_ID matchX2FileFunction( X2_ATTRIBUTE_FILEFUNCTION* aFileFunction )
    {
        return DIALOG_MAP_GERBER_LAYERS_TO_PCB::matchX2FileFunction( aFileFunction );
    }

    static bool exportEmptyBoard( const wxString& aPath, int aCopperLayers )
    {
        GERBER_FILE_IMAGE_LIST                   images;
        std::array<int, GERBER_DRAWLAYERS_COUNT> layerLookup;
        layerLookup.fill( UNSELECTED_LAYER );

        GBR_TO_PCB_EXPORTER exporter( &images, nullptr, aPath );
        return exporter.ExportPcb( layerLookup.data(), aCopperLayers );
    }
};


class TEMP_GERBVIEW_FILE
{
public:
    TEMP_GERBVIEW_FILE() :
            m_path( wxFileName::CreateTempFileName( wxS( "kicad_gerbview_layers_" ) ) )
    {
    }

    ~TEMP_GERBVIEW_FILE()
    {
        if( !m_path.IsEmpty() )
            wxRemoveFile( m_path );
    }

    const wxString& Path() const { return m_path; }

    wxString Read() const
    {
        wxString content;
        wxFFile  file( m_path, wxS( "rb" ) );

        if( file.IsOpened() )
            file.ReadAll( &content );

        return content;
    }

private:
    wxString m_path;
};


static PCB_LAYER_ID matchX2CopperCommand( const char* aCommand )
{
    std::string  buffer( aCommand );
    char*        text = buffer.data();
    int          lineNumber = 1;
    X2_ATTRIBUTE attribute;

    BOOST_REQUIRE( attribute.ParseAttribCmd( nullptr, buffer.data(), buffer.size() + 1, text, lineNumber ) );
    BOOST_REQUIRE( attribute.IsFileFunction() );

    X2_ATTRIBUTE_FILEFUNCTION fileFunction( attribute );
    return GERBER_LAYER_MAPPING_TEST_FIXTURE::matchX2FileFunction( &fileFunction );
}


BOOST_AUTO_TEST_SUITE( GerberLayerMapping )


BOOST_AUTO_TEST_CASE( HighCopperLayerMappings )
{
    BOOST_CHECK_EQUAL( matchX2CopperCommand( ".FileFunction,Copper,L63,Inr*%" ), In62_Cu );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchKiCadGerberFileName( wxT( "board-In62_Cu.gbr" ) ),
                       In62_Cu );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchAltiumGerberExtension( wxT( "board.g62" ) ), In62_Cu );

    // Reject zero, leading-zero, and out-of-range layer numbers.
    BOOST_CHECK_EQUAL( matchX2CopperCommand( ".FileFunction,Copper,L1,Inr*%" ), UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( matchX2CopperCommand( ".FileFunction,Copper,L02,Inr*%" ), UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( matchX2CopperCommand( ".FileFunction,Copper,L64,Inr*%" ), UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchAltiumGerberExtension( wxT( "board.g0" ) ),
                       UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchAltiumGerberExtension( wxT( "board.g01" ) ),
                       UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchAltiumGerberExtension( wxT( "board.g63" ) ),
                       UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchKiCadGerberFileName( wxT( "board-In0_Cu.gbr" ) ),
                       UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchKiCadGerberFileName( wxT( "board-In01_Cu.gbr" ) ),
                       UNDEFINED_LAYER );
    BOOST_CHECK_EQUAL( GERBER_LAYER_MAPPING_TEST_FIXTURE::matchKiCadGerberFileName( wxT( "board-In63_Cu.gbr" ) ),
                       UNDEFINED_LAYER );
}


BOOST_AUTO_TEST_CASE( CopperLayerCountSelectsBoardFileVersion )
{
    TEMP_GERBVIEW_FILE output;

    // Literals, so a wrong exporter constant cannot pass
    wxString legacyVersion = wxS( "20240928" );
    wxString expandedVersion = wxS( "20261218" );

    BOOST_REQUIRE( GERBER_LAYER_MAPPING_TEST_FIXTURE::exportEmptyBoard( output.Path(), GBR_EXPORT_BOARD_FILE_MAX_CU ) );
    BOOST_CHECK_NE( output.Read().Find( wxS( "(kicad_pcb (version " ) + legacyVersion + wxS( ")" ) ), wxNOT_FOUND );

    BOOST_REQUIRE(
            GERBER_LAYER_MAPPING_TEST_FIXTURE::exportEmptyBoard( output.Path(), GBR_EXPORT_BOARD_FILE_MAX_CU + 2 ) );
    wxString highLayerHeader = output.Read();

    BOOST_CHECK_NE( highLayerHeader.Find( wxS( "(kicad_pcb (version " ) + expandedVersion + wxS( ")" ) ), wxNOT_FOUND );
    BOOST_CHECK_NE( highLayerHeader.Find( wxS( "(66 In32.Cu signal)" ) ), wxNOT_FOUND );

    BOOST_REQUIRE( GERBER_LAYER_MAPPING_TEST_FIXTURE::exportEmptyBoard( output.Path(), MAX_CU_LAYERS ) );
    wxString maxLayerHeader = output.Read();

    BOOST_CHECK_NE( maxLayerHeader.Find( wxS( "(kicad_pcb (version " ) + expandedVersion + wxS( ")" ) ), wxNOT_FOUND );
    BOOST_CHECK_NE( maxLayerHeader.Find( wxS( "(126 In62.Cu signal)" ) ), wxNOT_FOUND );
}


BOOST_AUTO_TEST_SUITE_END()
