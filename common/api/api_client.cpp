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

#include <api/api_client.h>
#include <nng_compat.h>

#include <cstring>

#include <fmt/format.h>
#include <wx/log.h>
#include <wx/translation.h>


KICAD_API_CLIENT::KICAD_API_CLIENT( int aTimeoutMs, bool aBlock ) :
        m_socket(),
        m_isOpen( false ),
        m_isConnected( false ),
        m_block( aBlock )
{
    EnsureNngInitialized();

    int ret = nng_req0_open( &m_socket );

    if( ret == NNG_OK )
    {
        m_isOpen = true;
        nng_socket_set_ms( m_socket, NNG_OPT_RECVTIMEO, aTimeoutMs );
        nng_socket_set_ms( m_socket, NNG_OPT_SENDTIMEO, aTimeoutMs );
    }
    else
    {
        m_lastError = wxString::Format( wxS( "nng_req0_open failed: %s" ), wxString::FromUTF8( nng_strerror( static_cast<nng_err>( ret ) ) ) );
    }
}


KICAD_API_CLIENT::~KICAD_API_CLIENT()
{
    if( m_isOpen )
        nng_close( m_socket );
}


bool KICAD_API_CLIENT::Connect( const wxString& aSocketUrl )
{
    if( !m_isOpen )
        return false;

    if( m_isConnected )
        return true;

    int ret = nng_dial( m_socket, aSocketUrl.ToStdString().c_str(), nullptr, 0 );

    if( ret != NNG_OK )
    {
        m_lastError = wxString::Format( wxS( "nng_dial failed: %s" ), wxString::FromUTF8( nng_strerror( static_cast<nng_err>( ret ) ) ) );
        return false;
    }

    m_isConnected = true;
    return true;
}


void KICAD_API_CLIENT::Disconnect()
{
    if( m_isOpen )
    {
        nng_close( m_socket );
        m_isOpen = false;
        m_isConnected = false;

        int ret = nng_req0_open( &m_socket );

        if( ret == NNG_OK )
        {
            m_isOpen = true;
            nng_socket_set_ms( m_socket, NNG_OPT_RECVTIMEO, 10000 );
            nng_socket_set_ms( m_socket, NNG_OPT_SENDTIMEO, 10000 );
        }
    }
}


bool KICAD_API_CLIENT::Send( const google::protobuf::Message& aRequest, kiapi::common::ApiResponse& aResponse,
                             const std::string& aClientName )
{
    if( !IsConnected() )
    {
        m_lastError = wxS( "API client is not connected" );
        return false;
    }

    kiapi::common::ApiRequest request;
    request.mutable_header()->set_client_name( aClientName );

    if( !request.mutable_message()->PackFrom( aRequest ) )
    {
        m_lastError = wxS( "Failed to pack command into ApiRequest" );
        return false;
    }

    std::string requestStr = request.SerializeAsString();
    nng_msg*    sendMsg = nullptr;
    int         ret = nng_msg_alloc( &sendMsg, requestStr.size() );

    if( ret != NNG_OK )
    {
        m_lastError = wxS( "nng_msg_alloc failed" );
        return false;
    }

    if( !requestStr.empty() )
        std::memcpy( nng_msg_body( sendMsg ), requestStr.data(), requestStr.size() );

    ret = nng_sendmsg( m_socket, sendMsg, 0 );

    if( ret != NNG_OK )
    {
        nng_msg_free( sendMsg );
        m_lastError = wxString::Format( wxS( "nng_sendmsg failed: %s" ), wxString::FromUTF8( nng_strerror( static_cast<nng_err>( ret ) ) ) );
        return false;
    }

    nng_msg* replyMsg = nullptr;
    int      flags = m_block ? 0 : NNG_FLAG_NONBLOCK;

    ret = nng_recvmsg( m_socket, &replyMsg, flags );

    if( ret != NNG_OK )
    {
        m_lastError = wxString::Format( wxS( "nng_recvmsg failed: %s" ), wxString::FromUTF8( nng_strerror( static_cast<nng_err>( ret ) ) ) );
        return false;
    }

    std::string responseStr( static_cast<const char*>( nng_msg_body( replyMsg ) ),
                             nng_msg_len( replyMsg ) );
    nng_msg_free( replyMsg );

    if( !aResponse.ParseFromString( responseStr ) )
    {
        m_lastError = wxS( "Failed to parse reply from KiCad" );
        return false;
    }

    return true;
}
