#!/usr/bin/env bash
set -euo pipefail

if ! command -v apt-get >/dev/null; then
    printf '%s\n' 'Dieses Skript benötigt ein Linux-System mit apt-get.' >&2
    exit 1
fi

apt=(apt-get)
if (( EUID != 0 )); then
    if ! command -v sudo >/dev/null; then
        printf '%s\n' 'Bitte prepare.sh als root ausführen oder sudo bereitstellen.' >&2
        exit 1
    fi
    apt=(sudo apt-get)
fi

"${apt[@]}" update
"${apt[@]}" install --yes --no-install-recommends \
    build-essential ca-certificates cmake curl git ninja-build pkg-config \
    qt6-base-dev qt6-l10n-tools qt6-translations-l10n qt6-wayland \
    libjpeg-dev libpulse-dev libxml2-dev zlib1g-dev \
    gfortran libfftw3-dev libboost-dev libcurl4-openssl-dev nlohmann-json3-dev
