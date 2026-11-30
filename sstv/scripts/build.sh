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

gui=ON
if [[ ${1:-} == --library-only ]]; then
    gui=OFF
    shift
fi

project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_root=${KMSSTV_BUILD_DIR:-"$project_dir/build/$platform"}
prefix=$(native_path "${KMSSTV_INSTALL_DIR:-"$project_dir/dist/$platform"}")
sstv_build=$(native_path "$build_root/sstv")
liquid_ref=${KMSSTV_LIQUID_REF:-10041f70cebbe3b97887e75bb41e48b73dda1b23}
liquid_build=${KMSSTV_LIQUID_BUILD_DIR:-}
liquid_license=${KMSSTV_LIQUID_LICENSE:-}
options=("-DKMSSTV_BUILD_GUI=$gui" "-DKMSSTV_LIQUID_REF=$liquid_ref")

if [[ $gui == ON ]]; then
    audio_prefix=${KMAUDIO_PREFIX:-}
    if [[ -z $audio_prefix ]]; then
        audio_dir=${KMAUDIO_SOURCE_DIR:-"$project_dir/../audio"}
        if [[ ! -f $audio_dir/CMakeLists.txt ]]; then
            printf 'KMaudio-Quellcode fehlt unter %s. KMAUDIO_SOURCE_DIR oder KMAUDIO_PREFIX setzen.\n' "$audio_dir" >&2
            exit 1
        fi
        audio_build=$(native_path "$build_root/audio")
        audio_options=(-DKMAUDIO_BUILD_GUI=OFF "-DKMAUDIO_LIQUID_REF=$liquid_ref")
        if [[ -n ${KMAUDIO_LIQUID_SOURCE_DIR:-} ]]; then
            audio_options+=("-DFETCHCONTENT_SOURCE_DIR_KMAUDIO_LIQUID=$(native_path "$KMAUDIO_LIQUID_SOURCE_DIR")")
        fi
        if [[ -n ${KMAUDIO_MINIAUDIO_SOURCE_DIR:-} ]]; then
            audio_options+=("-DFETCHCONTENT_SOURCE_DIR_KMAUDIO_MINIAUDIO=$(native_path "$KMAUDIO_MINIAUDIO_SOURCE_DIR")")
        fi
        cmake -S "$(native_path "$audio_dir")" -B "$audio_build" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib "${audio_options[@]}"
        cmake --build "$audio_build" --parallel
        cmake --install "$audio_build" --prefix "$prefix"
        audio_prefix=$prefix
        if [[ -z $liquid_build ]]; then
            liquid_build=$audio_build/_deps/kmaudio_liquid-build
            liquid_license=$prefix/share/KMaudio/licenses/LiquidDSP.txt
        fi
    fi
    options+=(-UKMaudio_DIR "-DCMAKE_PREFIX_PATH=$(native_path "$audio_prefix")")
fi

if [[ -n $liquid_build && -n $liquid_license ]]; then
    liquid_build=$(native_path "$liquid_build")
    liquid_license=$(native_path "$liquid_license")
fi

cmake -S "$(native_path "$project_dir")" -B "$sstv_build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib "${options[@]}" \
    "-DKMSSTV_LIQUID_BUILD_DIR=$liquid_build" "-DKMSSTV_LIQUID_LICENSE=$liquid_license" "$@"
cmake --build "$sstv_build" --parallel
ctest --test-dir "$sstv_build" --output-on-failure
cmake --install "$sstv_build" --prefix "$prefix"
