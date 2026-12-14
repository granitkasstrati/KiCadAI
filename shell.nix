{ pkgs ? import <nixpkgs> {} }:
pkgs.mkShell {
    nativeBuildInputs = with pkgs; [
        ninja
        mold
        cmake
        pkg-config
        cmakeCurses
        pkg-config
        gnugrep
        doxygen
        dblatex
        po4a
        asciidoc
        source-highlight
    ];

    buildInputs = with pkgs; [
        clang-tools
        bear
        # Graphics
        cairo
        libpng
        libGL
        libGLU
        mesa
        libX11
        gtk3
        glm
        vulkan-headers
        vulkan-loader
        vulkan-tools-lunarg
        vulkan-tools
        glslang

        ngspice
        libngspice

        # wxWidgets
        wxwidgets_3_2

        # Compression and cryptography
        bzip2
        openssl
        zstd
        zlib

        # Python
        python3
        python3Packages.pytest
        python3Packages.cairosvg
        python3Packages.numpy

        # OpenCASCADE
        opencascade-occt

        # Git and secrets
        libgit2
        libsecret

        # Boost
        boost

        # Networking
        curl
        ngspice
        unixodbc
        sqlite

        # Other libraries
        libspnav
        nng
        protobuf
        protobufc
        shared-mime-info
        zint-qt
        poppler
    ];

    NIX_LDFLAGS = "-fuse-ld=mold";

    shellHooks = ''
        echo Build command is "'cmake -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_FLAGS=-fuse-ld=mold -DOCC_INCLUDE_DIR=${pkgs.opencascade-occt}/include/opencascade ../../'"
    '';
}
