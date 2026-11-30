#!/usr/bin/env bash
set -euo pipefail

gui=1
if [[ ${1:-} == --library-only ]]; then
    gui=0
    shift
fi
if (( $# != 0 )); then
    echo "Aufruf: $0 [--library-only]" >&2
    exit 1
fi

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    packages=(git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja)
    if (( gui )); then
        packages+=(mingw-w64-ucrt-x86_64-qt6-base)
    fi
    pacman -S --needed "${packages[@]}"
elif [[ $(uname -s) == Linux ]]; then
    apt=(apt-get)
    if (( EUID != 0 )); then
        apt=(sudo apt-get)
    fi
    packages=(build-essential ca-certificates cmake git ninja-build)
    if (( gui )); then
        packages+=(qt6-base-dev libpulse0)
    fi
    "${apt[@]}" update
    "${apt[@]}" install --yes "${packages[@]}"
else
    echo 'Unter Windows die MSYS2-UCRT64-Shell verwenden.' >&2
    exit 1
fi
