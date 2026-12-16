find_package( nng QUIET CONFIG )

if( TARGET nng::nng )
    get_target_property( NNG_INCLUDE_DIR nng::nng INTERFACE_INCLUDE_DIRECTORIES )
    get_target_property( NNG_LIBRARY nng::nng IMPORTED_LOCATION )

    if( NOT NNG_LIBRARY )
        get_target_property( _nng_configs nng::nng IMPORTED_CONFIGURATIONS )
        foreach( _cfg IN LISTS _nng_configs )
            get_target_property( NNG_LIBRARY nng::nng "IMPORTED_LOCATION_${_cfg}" )
            if( NNG_LIBRARY )
                break()
            endif()
        endforeach()
    endif()
endif()

if( NOT NNG_INCLUDE_DIR OR NOT NNG_LIBRARY )
    find_package( PkgConfig )

    if( PKG_CONFIG_FOUND )
        pkg_check_modules( _NNG nng )
    endif()

    find_path( NNG_INCLUDE_DIR
        NAMES
            nng/nng.h
        HINTS
            ${_NNG_INCLUDE_DIRS}
        PATH_SUFFIXES
            include
        )

    find_library( NNG_LIBRARY
        NAMES
            nng
        HINTS
            ${_NNG_LIBRARY_DIRS}
        PATH_SUFFIXES
            "lib"
            "local/lib"
        )
endif()

include( FindPackageHandleStandardArgs )
find_package_handle_standard_args( nng
        REQUIRED_VARS NNG_INCLUDE_DIR NNG_LIBRARY )

mark_as_advanced( NNG_INCLUDE_DIR NNG_LIBRARY )
