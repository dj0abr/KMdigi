#!/usr/bin/env bash
set -euo pipefail

if [[ ${MSYSTEM:-} != UCRT64 ]]; then
    echo 'Bitte in der MSYS2-UCRT64-Shell ausführen.' >&2
    exit 1
fi

project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${KMAUDIO_BUILD_DIR:-"$project_dir/build/windows"}
install_dir=${KMAUDIO_INSTALL_DIR:-"$project_dir/dist/windows"}

cmake -S "$(cygpath -m "$project_dir")" -B "$(cygpath -m "$build_dir")" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$(cygpath -m "$build_dir")" --parallel
cmake --install "$(cygpath -m "$build_dir")" --prefix "$(cygpath -m "$install_dir")"
