#!/usr/bin/env bash
set -euo pipefail

project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
platform=linux
extension=
if [[ ${MSYSTEM:-} == UCRT64 ]]; then
    platform=windows
    extension=.exe
fi
build_root=${KMKGSTV_BUILD_DIR:-"$project_dir/build/$platform"}
tester=${1:-"$build_root/kgstv/kmkgstv-udp-test$extension"}
if [[ $# -gt 1 || ! -f $tester ]]; then
    printf 'Aufruf: %s [Pfad zur gebauten kmkgstv-udp-test-Datei]\n' "$0" >&2
    exit 1
fi
mkdir -p -- "$build_root"
temp_dir=$(mktemp -d "$build_root/kgstv-fixtures.XXXXXX")
trap 'rm -rf -- "$temp_dir"' EXIT

mirror=https://raw.githubusercontent.com/barisdinc/multiplatform-KGSTV/main/research/sampleaudio

fetch() {
    local filename=$1 hash=$2
    curl --fail --silent --show-error --location --max-time 60 "$mirror/$filename" -o "$temp_dir/$filename"
    printf '%s  %s\n' "$hash" "$temp_dir/$filename" | sha256sum --check --status
}

fetch 1.0_scale.png 261206b4d2b5abad71083c57f15d8df2c2667feaee001786ed693998e7d59d24
fetch 5scale.png afb42abce8ce372a27f51ac11b2adc5ddf519506e7c87d244bc0fa025d992d4e
for reference in 1.0_scale 5scale; do
    ffmpeg -nostdin -v error -i "$temp_dir/$reference.png" -pix_fmt rgb24 \
        -f rawvideo "$temp_dir/$reference.rgb"
done

while read -r filename mode fec hash reference; do
    fetch "$filename" "$hash"
    ffmpeg -nostdin -y -v error -i "$temp_dir/$filename" -ar 12000 -ac 1 \
        -f s16le "$temp_dir/audio.pcm"
    options=()
    if [[ $reference != - ]]; then
        options+=("$temp_dir/$reference.rgb")
    fi
    printf '%s\n' "$filename"
    "$tester" "$temp_dir/audio.pcm" "$mode" "$fec" "${options[@]}"
done <<'RECORDINGS'
KG-STV_MSK_Norm.mp3 msk norm ebde49193c6cedaade13cc324cc6ae935b55688ec926db27ee6cb279ea4c7dd0 1.0_scale
KG-STV_MSK_Convolution.mp3 msk conv a1cd620a7f6bcff7e5e41a8c239d3656c3fd44107f86f98804f346a72efcf6db 1.0_scale
KG-STV_4LFSK_Norm.mp3 4fsk norm 6f65c15ba9065df2e0c781bbe9b3c19d890079cdc77985b96140e58b445613e7 1.0_scale
KG-STV_4LFSK_Convolution.mp3 4fsk conv 17d7ff89155a0fbcdf1fe08ba10ac8101c09606db7fa638a436c2771dad538e7 1.0_scale
KG-STV_.50_scale.mp3 4fsk norm c7fcd1504d549a4d69dc9635938f8628e6fb34514df4fd0d0762bfcec75ca56a 5scale
KG-STV_.10_scale.mp3 4fsk norm 6ff1f4496c12e9797e02723cc7229bbb358a162f6e5ed961135c84c9ba180521 -
RECORDINGS
