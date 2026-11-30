#!/usr/bin/env bash
set -euo pipefail

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    platform=windows
elif [[ $(uname -s) == Linux ]]; then
    platform=linux
else
    printf '%s\n' 'Unter Windows die MSYS2-UCRT64-Shell verwenden.' >&2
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
build_root=${KMKGSTV_BUILD_DIR:-"$project_dir/build/$platform"}
prefix=$(native_path "${KMKGSTV_INSTALL_DIR:-"$project_dir/dist/$platform"}")
kgstv_build=$(native_path "$build_root/kgstv")
audio_dir=${KMAUDIO_SOURCE_DIR:-"$project_dir/../audio"}
audio_prefix=${KMAUDIO_PREFIX:-}
liquid_build=${KMKGSTV_LIQUID_BUILD_DIR:-}
liquid_license=${KMKGSTV_LIQUID_LICENSE:-}
liquid_ref=${KMKGSTV_LIQUID_REF:-10041f70cebbe3b97887e75bb41e48b73dda1b23}
options=(-U KMaudio_DIR "-DKMKGSTV_BUILD_GUI=$gui" "-DKMKGSTV_LIQUID_REF=$liquid_ref")

audio_default_prefix=$audio_dir/dist/$platform
if [[ $gui == ON && -z $audio_prefix ]]; then
    if [[ -f $audio_default_prefix/lib/cmake/KMaudio/KMaudioConfig.cmake ]]; then
        audio_prefix=$audio_default_prefix
    else
        if [[ ! -f $audio_dir/CMakeLists.txt ]]; then
            printf 'KMaudio fehlt unter %s. KMAUDIO_SOURCE_DIR oder KMAUDIO_PREFIX setzen.\n' "$audio_dir" >&2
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
        if [[ -z $liquid_build && -z $liquid_license ]]; then
            liquid_build=$audio_build/_deps/kmaudio_liquid-build
            liquid_license=$prefix/share/KMaudio/licenses/LiquidDSP.txt
        fi
    fi
fi
if [[ $gui == ON ]]; then
    options+=("-DCMAKE_PREFIX_PATH=$(native_path "$audio_prefix")")
fi

if [[ -z $liquid_build && -z $liquid_license ]]; then
    for audio_build in "$audio_dir/build/$platform" "$audio_dir/build/$platform/audio"; do
        candidate=$audio_build/_deps/kmaudio_liquid-build
        license=$audio_build/_deps/kmaudio_liquid-src/LICENSE
        if [[ -f $candidate/libliquid.a && -f $candidate/liquid/liquid.h && -f $license ]]; then
            liquid_build=$candidate
            liquid_license=$license
            break
        fi
    done
fi
if [[ -n $liquid_build || -n $liquid_license ]]; then
    if [[ -z $liquid_build || -z $liquid_license ]]; then
        printf '%s\n' 'KMKGSTV_LIQUID_BUILD_DIR und KMKGSTV_LIQUID_LICENSE gemeinsam setzen.' >&2
        exit 1
    fi
    liquid_build=$(native_path "$liquid_build")
    liquid_license=$(native_path "$liquid_license")
fi

cmake -S "$(native_path "$project_dir")" -B "$kgstv_build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
    "-DKMKGSTV_LIQUID_BUILD_DIR=$liquid_build" "-DKMKGSTV_LIQUID_LICENSE=$liquid_license" \
    "${options[@]}" "$@"
cmake --build "$kgstv_build" --parallel
ctest --test-dir "$kgstv_build" --output-on-failure
cmake --install "$kgstv_build" --prefix "$prefix"
