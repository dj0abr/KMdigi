#!/usr/bin/env bash
set -euo pipefail

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    pacman -S --needed git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
        mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base
elif [[ $(uname -s) == Linux ]]; then
    apt=(apt-get)
    if (( EUID != 0 )); then
        apt=(sudo apt-get)
    fi
    "${apt[@]}" update
    "${apt[@]}" install --yes build-essential ca-certificates cmake git ninja-build qt6-base-dev libpulse0
else
    echo 'Unter Windows die MSYS2-UCRT64-Shell verwenden.' >&2
    exit 1
fi
