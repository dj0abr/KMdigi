#!/usr/bin/env bash
set -euo pipefail

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    platform=windows
elif [[ $(uname -s) == Linux ]]; then
    platform=linux
else
    echo 'Unter Windows die MSYS2-UCRT64-Shell verwenden.' >&2
    exit 1
fi

native_path() {
    if [[ $platform == windows ]]; then
        cygpath -am "$1"
    else
        realpath -m -- "$1"
    fi
}

mode=both
case ${1:-} in
    --audio-only) mode=audio; shift ;;
    --rtty-only) mode=rtty; shift ;;
esac

project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
audio_dir=${KMAUDIO_SOURCE_DIR:-"$project_dir/../audio"}
build_root=${KMRTTY_BUILD_DIR:-"$project_dir/build/$platform"}
prefix=$(native_path "${KMRTTY_INSTALL_DIR:-"$project_dir/dist/$platform"}")
rtty_build=$(native_path "$build_root/rtty")
liquid_ref=${KMRTTY_LIQUID_REF:-10041f70cebbe3b97887e75bb41e48b73dda1b23}
rtty_options=(-DKMRTTY_BUILD_GUI=OFF "-DKMRTTY_LIQUID_REF=$liquid_ref"
    -DKMRTTY_LIQUID_BUILD_DIR= -DKMRTTY_LIQUID_LICENSE=)

if [[ $mode != rtty ]]; then
    if [[ ! -f $audio_dir/CMakeLists.txt ]]; then
        printf 'KMaudio-Quellcode fehlt unter %s. KMAUDIO_SOURCE_DIR setzen.\n' "$audio_dir" >&2
        exit 1
    fi
    audio_build=$(native_path "$build_root/audio")
    audio_options=(-DKMAUDIO_BUILD_GUI=OFF "-DKMAUDIO_LIQUID_REF=$liquid_ref")
    if [[ $mode == audio ]]; then
        audio_options+=("$@")
    fi

    cmake -S "$(native_path "$audio_dir")" -B "$audio_build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release "${audio_options[@]}"
    cmake --build "$audio_build" --parallel
    cmake --install "$audio_build" --prefix "$prefix"

    if [[ $mode == audio ]]; then
        exit 0
    fi
    rtty_options=(-DKMRTTY_BUILD_GUI=ON "-DCMAKE_PREFIX_PATH=$prefix"
        "-DKMRTTY_LIQUID_BUILD_DIR=$audio_build/_deps/kmaudio_liquid-build"
        "-DKMRTTY_LIQUID_LICENSE=$prefix/share/KMaudio/licenses/LiquidDSP.txt")
fi

cmake -S "$(native_path "$project_dir")" -B "$rtty_build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release "${rtty_options[@]}" "$@"
cmake --build "$rtty_build" --parallel
ctest --test-dir "$rtty_build" --output-on-failure
cmake --install "$rtty_build" --prefix "$prefix"
