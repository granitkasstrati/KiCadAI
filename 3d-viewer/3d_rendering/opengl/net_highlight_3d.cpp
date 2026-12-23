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
#include "../../3d_canvas/eda_3d_canvas.h"
#include "../../3d_viewer/eda_3d_viewer_frame.h"

#include <board.h>
#include <pcb_base_frame.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_painter.h>
#include <view/view.h>

#include <wx/log.h>
#include <wx/utils.h>


NET_HIGHLIGHT_3D::NET_HIGHLIGHT_3D( RENDER_3D_OPENGL& aRenderer ) :
        m_renderer( aRenderer )
{
}


NET_HIGHLIGHT_3D::~NET_HIGHLIGHT_3D() = default;


void NET_HIGHLIGHT_3D::Clear()
{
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
    std::set<int> currentNets = queryHighlightedNets();
    const BOARD*  currentBoard = m_renderer.m_boardAdapter.GetBoard();

    if( currentBoard != m_cachedBoard || currentNets != m_activeNetCodes )
    {
        m_cachedBoard = currentBoard;
        m_activeNetCodes = std::move( currentNets );
        m_meshDirty = true;

        wxLogTrace( wxT( "KI_TRACE_EDA_3D_VIEWER" ),
                    wxT( "NET_HIGHLIGHT_3D::SyncState active nets=%zu first=%d" ),
                    m_activeNetCodes.size(),
                    m_activeNetCodes.empty() ? -1 : *m_activeNetCodes.begin() );
    }

    return !m_activeNetCodes.empty();
}
