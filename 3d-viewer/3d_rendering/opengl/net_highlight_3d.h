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

#ifndef NET_HIGHLIGHT_3D_H
#define NET_HIGHLIGHT_3D_H

#include <layer_ids.h>
#include <plugins/3dapi/xv3d_types.h>

#include <map>
#include <memory>
#include <set>
#include <unordered_set>

class BOARD;
class BOARD_ITEM;
class EDA_3D_VIEWER_FRAME;
class FOOTPRINT;
class OPENGL_RENDER_LIST_DEFERRED;
class RENDER_3D_OPENGL;

namespace KIGFX
{
class PCB_RENDER_SETTINGS;
}

/**
 * Synchronizes active 2D net-highlight state from the parent PCB editor and
 * manages cached 3D highlight geometry for the OpenGL renderer.
 */
class NET_HIGHLIGHT_3D
{
public:
    static constexpr float DIM_FACTOR = 0.28f;
    static constexpr float BOARD_BODY_ALPHA_SCALE = 0.18f;
    static constexpr float SOLDER_MASK_ALPHA_SCALE = 0.18f;
    static constexpr float CONNECTED_FP_OPACITY_SCALE = 0.28f;
    static constexpr float OTHER_FP_OPACITY_SCALE = 0.12f;
    static constexpr float ZONE_HIGHLIGHT_OPACITY = 0.36f;

    explicit NET_HIGHLIGHT_3D( RENDER_3D_OPENGL& aRenderer );
    ~NET_HIGHLIGHT_3D();

    void Clear();

    /**
     * Synchronize active highlighted netcodes from the parent 2D PCB editor or BOARD.
     *
     * @return true if one or more connected nets are currently highlighted.
     */
    bool SyncState();

    void EnsureMeshesBuilt();

    bool                 IsActive() const noexcept { return !m_activeNetCodes.empty(); }
    const std::set<int>& GetActiveNetCodes() const noexcept { return m_activeNetCodes; }
    bool                 IsMeshDirty() const noexcept { return m_meshDirty; }

    const std::map<PCB_LAYER_ID, std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>>& GetLayerLists() const noexcept
    {
        return m_netLayerLists;
    }

    const std::map<PCB_LAYER_ID, std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>>& GetZoneLayerLists() const noexcept
    {
        return m_netZoneLayerLists;
    }

    const std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>& GetBarrelList() const noexcept { return m_netBarrels; }

    void  ApplySetupMaterialsDimming();
    void  SetDimmedLayerMaterial( PCB_LAYER_ID aLayerID );
    void  AdjustBoardBodyMaterial();
    float GetFootprintOpacityScale( const FOOTPRINT* aFootprint ) const noexcept;
    void  Render();

private:
    EDA_3D_VIEWER_FRAME*        findViewerFrame() const;
    std::set<int>               queryHighlightedNets() const;
    KIGFX::PCB_RENDER_SETTINGS* getPcbRenderSettings() const;
    SFVEC3F                     resolveHighlightLayerColor( const BOARD_ITEM* aSampleItem, PCB_LAYER_ID aLayer ) const;
    SFVEC3F                     getHighlightLayerColor( PCB_LAYER_ID aLayer ) const;
    void                        clearMeshes();
    void                        rebuildMeshes();

    RENDER_3D_OPENGL& m_renderer;
    const BOARD*      m_cachedBoard = nullptr;
    std::set<int>     m_activeNetCodes;
    bool              m_meshDirty = false;
    bool              m_cachedShowZones = true;
    bool              m_cachedCopperThickness = true;

    std::map<PCB_LAYER_ID, std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>> m_netLayerLists;
    std::map<PCB_LAYER_ID, std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>> m_netZoneLayerLists;
    std::shared_ptr<OPENGL_RENDER_LIST_DEFERRED>                         m_netBarrels;
    std::map<PCB_LAYER_ID, SFVEC3F>                                      m_netLayerColors;
    std::unordered_set<const FOOTPRINT*>                                 m_connectedFootprints;
};

#endif // NET_HIGHLIGHT_3D_H
