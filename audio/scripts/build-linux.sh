#!/usr/bin/env bash
set -euo pipefail

project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${KMAUDIO_BUILD_DIR:-"$project_dir/build/linux"}
install_dir=${KMAUDIO_INSTALL_DIR:-"$project_dir/dist/linux"}

cmake -S "$project_dir" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$build_dir" --parallel
cmake --install "$build_dir" --prefix "$install_dir"
