#!/usr/bin/env bash
set -euo pipefail

apt=(apt-get)
if (( EUID != 0 )); then
    apt=(sudo apt-get)
fi

"${apt[@]}" update
"${apt[@]}" install --yes build-essential cmake git ninja-build qt6-base-dev libpulse0
