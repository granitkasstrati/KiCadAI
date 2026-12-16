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

#ifndef MDW_NNG_COMPAT_H
#define MDW_NNG_COMPAT_H

#include <cstdlib>
#include <mutex>
#include <nng/nng.h>

#if !defined( NNG_MAJOR_VERSION ) || NNG_MAJOR_VERSION < 2
using nng_err = int;
constexpr nng_err NNG_OK = 0;
#else
inline int nng_close( nng_socket aSocket )
{
    return nng_socket_close( aSocket );
}

inline void nng_send_aio( nng_socket aSocket, nng_aio* aAio )
{
    nng_socket_send( aSocket, aAio );
}

inline void nng_recv_aio( nng_socket aSocket, nng_aio* aAio )
{
    nng_socket_recv( aSocket, aAio );
}
#endif

inline void EnsureMdwNngInitialized()
{
#if defined( NNG_MAJOR_VERSION ) && NNG_MAJOR_VERSION >= 2
    static std::once_flag initFlag;
    std::call_once( initFlag, []() {
        if( nng_init( nullptr ) == NNG_OK )
            std::atexit( nng_fini );
    } );
#endif
}

#endif // MDW_NNG_COMPAT_H
