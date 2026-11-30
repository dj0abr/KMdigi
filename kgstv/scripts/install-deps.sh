#!/usr/bin/env bash
set -euo pipefail

gui=1
if [[ ${1:-} == --library-only ]]; then
    gui=0
    shift
fi
if (( $# != 0 )); then
    printf 'Aufruf: %s [--library-only]\n' "$0" >&2
    exit 1
fi

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    packages=(git curl mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake
        mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-ffmpeg)
    if (( gui )); then
        packages+=(mingw-w64-ucrt-x86_64-qt6-base)
    fi
    pacman -S --needed "${packages[@]}"
elif [[ $(uname -s) == Linux ]]; then
    apt=(apt-get)
    if (( EUID != 0 )); then
        apt=(sudo apt-get)
    fi
    packages=(build-essential ca-certificates cmake curl ffmpeg git libliquid-dev ninja-build)
    if (( gui )); then
        packages+=(qt6-base-dev libpulse0)
    fi
    "${apt[@]}" update
    "${apt[@]}" install --yes "${packages[@]}"
else
    printf '%s\n' 'Unter Windows die MSYS2-UCRT64-Shell verwenden.' >&2
    exit 1
fi
