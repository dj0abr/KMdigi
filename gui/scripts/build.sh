#!/usr/bin/env bash
set -euo pipefail

if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    platform=windows
elif [[ $(uname -s) == Linux ]]; then
    platform=linux
else
    printf '%s\n' 'Unter Windows dieses Skript in der MSYS2-UCRT64-Shell ausführen.' >&2
    exit 1
fi

native_path() {
    if [[ $platform == windows ]]; then
        cygpath -am "$1"
    else
        realpath -m -- "$1"
    fi
}

project_dir=$(cd -- "$(dirname -- "$0")/.." && pwd)
module_dir=${KMDIGI_MODULE_SOURCE_DIR:-"$project_dir/.."}
build_dir=${KMDIGI_BUILD_DIR:-"$project_dir/build/$platform"}
install_dir=${KMDIGI_INSTALL_DIR:-"$project_dir/dist/$platform"}
liquid_ref=10041f70cebbe3b97887e75bb41e48b73dda1b23
ft8_source=${LIBFT8_SOURCE_DIR:-"$module_dir/../libft8"}
ft8_prefix=${LIBFT8_PREFIX:-"$build_dir/dependencies/libft8"}
if [[ -z ${LIBFT8_PREFIX:-} && ! -f $ft8_source/CMakeLists.txt ]]; then
    printf '%s\n' 'libft8 fehlt. LIBFT8_SOURCE_DIR oder LIBFT8_PREFIX setzen.' >&2
    exit 1
fi

package_dir() {
    local module=$1 prefix=$2 candidate config version_file minimum_minor=0
    local version_pattern='set\(PACKAGE_VERSION "1\.([0-9]+)\.'
    if [[ $module == KMaudio ]]; then
        minimum_minor=9
    elif [[ $module == KMkgstv ]]; then
        minimum_minor=4
    elif [[ $module == KMhsmodem ]]; then
        minimum_minor=4
    elif [[ $module == KMsstv ]]; then
        minimum_minor=3
    elif [[ $module == KMrtty ]]; then
        minimum_minor=2
    elif [[ $module == KMmmbake ]]; then
        minimum_minor=1
    fi
    for candidate in "$prefix"/lib "$prefix"/lib64 "$prefix"/lib/*; do
        config="$candidate/cmake/$module"
        version_file="$config/${module}ConfigVersion.cmake"
        if [[ -f $config/${module}Config.cmake && -r $version_file &&
              $(<"$version_file") =~ $version_pattern ]] &&
           (( BASH_REMATCH[1] >= minimum_minor )); then
            native_path "$config"
            return
        fi
    done
    return 1
}

module_options=()
configure_module() {
    local module=$1 subdir=$2 override=$3
    shift 3
    local prefix=${override:-"$module_dir/$subdir/dist/$platform"} package
    if ! package=$(package_dir "$module" "$prefix"); then
        if [[ -n $override ]]; then
            printf '%s: Passendes CMake-Paket fehlt in %s.\n' "$module" "$prefix" >&2
            return 1
        fi
        if [[ ! -f $module_dir/$subdir/CMakeLists.txt ]]; then
            printf '%s: Quellcode fehlt in %s.\n' "$module" "$module_dir/$subdir" >&2
            return 1
        fi
        local module_build
        module_build=$(native_path "$build_dir/modules/$subdir")
        prefix="$build_dir/dependencies/$subdir"
        cmake -S "$(native_path "$module_dir/$subdir")" -B "$module_build" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_TESTING=OFF "$@"
        cmake --build "$module_build" --parallel
        cmake --install "$module_build" --prefix "$(native_path "$prefix")"
        package=$(package_dir "$module" "$prefix")
    fi
    module_options+=("-D${module}_DIR=$package")
    local licenses="$prefix/share/$module/licenses"
    if [[ -d $licenses ]]; then
        mkdir -p "$install_dir/licenses/$module"
        cp "$licenses/"* "$install_dir/licenses/$module/"
    elif [[ -f $prefix/share/$module/LICENSE ]]; then
        mkdir -p "$install_dir/licenses/$module"
        cp "$prefix/share/$module/LICENSE" "$install_dir/licenses/$module/"
    fi
}

configure_module KMaudio audio "${KMAUDIO_PREFIX:-}" -DKMAUDIO_BUILD_GUI=OFF "-DKMAUDIO_LIQUID_REF=$liquid_ref"
configure_module KMrtty rtty "${KMRTTY_PREFIX:-}" -DKMRTTY_BUILD_GUI=OFF "-DKMRTTY_LIQUID_REF=$liquid_ref"
configure_module KMsstv sstv "${KMSSTV_PREFIX:-}" -DKMSSTV_BUILD_GUI=OFF "-DKMSSTV_LIQUID_REF=$liquid_ref"
configure_module KMkgstv kgstv "${KMKGSTV_PREFIX:-}" -DKMKGSTV_BUILD_GUI=OFF "-DKMKGSTV_LIQUID_REF=$liquid_ref"
configure_module KMhsmodem hsmodem "${KMHSMODEM_PREFIX:-}"
configure_module KMwaterfalltext wftext "${KMWATERFALLTEXT_PREFIX:-}"
configure_module KMpskbake pskbake "${KMPSKBAKE_PREFIX:-}" "-DLWKIT_SOURCE_DIR=$(native_path "$module_dir")"
configure_module KMmmbake mmbake "${KMMMBAKE_PREFIX:-}" "-DLWKIT_SOURCE_DIR=$(native_path "$module_dir")"

if [[ -z ${LIBFT8_PREFIX:-} ]]; then
    ft8_build=$(native_path "$build_dir/modules/libft8")
    cmake -S "$(native_path "$ft8_source")" -B "$ft8_build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_TESTING=OFF
    cmake --build "$ft8_build" --parallel
    cmake --install "$ft8_build" --prefix "$(native_path "$ft8_prefix")"
fi
module_options+=("-Dlibft8_ROOT=$(native_path "$ft8_prefix")")
if [[ -f $ft8_prefix/share/doc/libft8/COPYING ]]; then
    mkdir -p "$install_dir/licenses/libft8"
    cp "$ft8_prefix/share/doc/libft8/"{COPYING,AUTHORS} "$install_dir/licenses/libft8/"
fi

build_native=$(native_path "$build_dir")
cmake -S "$(native_path "$project_dir")" -B "$build_native" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_TESTING=ON \
    "${module_options[@]}" "$@"
cmake --build "$build_native" --parallel
ctest --test-dir "$build_native" --output-on-failure --no-tests=error
cmake --install "$build_native" --prefix "$(native_path "$install_dir")"
