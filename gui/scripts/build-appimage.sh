#!/usr/bin/env bash
set -euo pipefail

die() {
    printf '%s\n' "$*" >&2
    exit 1
}

if [[ ${1:-} == --help || ${1:-} == -h ]]; then
    printf '%s\n' \
        "Aufruf: ${0##*/} [CMake-Optionen]" \
        'Baut, testet und verpackt KMdigi mit Hamlib für Linux (curl und rigctld erforderlich).' \
        'Ausgabe: gui/dist/KMdigi-<Architektur>.AppImage' \
        'KMDIGI_APPIMAGE_DIR  Alternatives Ausgabeverzeichnis' \
        'QMAKE               Optionaler Pfad zu qmake aus dem verwendeten Qt-Kit'
    exit 0
fi

[[ $(uname -s) == Linux ]] || die 'Dieses Skript benötigt Linux.'
arch=$(uname -m)
case "$arch" in
    x86_64|aarch64) ;;
    i?86) arch=i386 ;;
    armv7l) arch=armhf ;;
    *) die "Keine linuxdeploy-Pakete für die Architektur $arch verfügbar." ;;
esac
command -v curl >/dev/null || die 'Für den Download der AppImage-Werkzeuge wird curl benötigt.'
rigctld=$(command -v rigctld) || die 'Für das AppImage wird rigctld benötigt (Debian/Ubuntu: libhamlib-utils).'

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
output_dir=$(realpath -m -- "${KMDIGI_APPIMAGE_DIR:-$script_dir/../dist}")
mkdir -p -- "$output_dir"
work_dir=$(mktemp -d "$output_dir/.kmdigi-appimage.XXXXXXXX")
trap 'rm -rf -- "$work_dir"' EXIT
app_dir="$work_dir/KMdigi.AppDir"
image_name="KMdigi-$arch.AppImage"

KMDIGI_INSTALL_DIR="$app_dir/usr" "$script_dir/build.sh" "$@" \
    -DCMAKE_INSTALL_BINDIR=bin -DCMAKE_INSTALL_LIBDIR=lib

# linuxdeploy excludes libusb by default. Hamlib needs it for USB backends.
if rigctld_libraries=$(ldd "$rigctld" 2>/dev/null); then
    libusb=$(sed -nE 's/^[[:space:]]*libusb-1\.0\.so\.0 => (\/.*) \(0x[[:xdigit:]]+\)$/\1/p' <<< "$rigctld_libraries")
    if [[ -n $libusb ]]; then
        install -Dm755 -- "$libusb" "$app_dir/usr/lib/libusb-1.0.so.0"
    fi
fi

license_dir="$app_dir/usr/licenses/Hamlib"
for license in /usr/share/doc/libhamlib-utils/copyright \
        /usr/share/common-licenses/{GPL-2,GPL-3,LGPL-2.1} \
        /usr/share/licenses/hamlib/*; do
    if [[ -f $license ]]; then
        install -Dm644 -- "$license" "$license_dir/${license##*/}"
    fi
done

for package in libusb-1.0-0 libreadline8 libtinfo6; do
    license="/usr/share/doc/$package/copyright"
    if [[ -f $license ]]; then
        install -Dm644 -- "$license" "$app_dir/usr/share/doc/$package/copyright"
    fi
done

binary="$app_dir/usr/bin/KMdigi"
qt_core=$(ldd "$binary" | sed -nE 's/^[[:space:]]*libQt[56]Core\.so\.[56] => (\/.*) \(0x[[:xdigit:]]+\)$/\1/p')
[[ -n $qt_core ]] || die "Die von KMdigi verwendete Qt-Bibliothek konnte nicht ermittelt werden."
qt_soname=${qt_core##*/}
qt_core=$(realpath -e -- "$qt_core")
qt_major=${qt_soname##*.}

# Bei parallelen Qt-Installationen müssen Bibliotheken und Plug-ins aus demselben Kit stammen.
if [[ -n ${QMAKE:-} ]]; then
    qmake_candidates=("$QMAKE")
else
    qmake_candidates=("${qt_core%/*}/../bin/qmake" "qmake$qt_major" "qmake-qt$qt_major"
        "/usr/lib/qt$qt_major/bin/qmake" qmake)
fi
qmake_path=
for candidate in "${qmake_candidates[@]}"; do
    candidate=$(command -v "$candidate") || continue
    qt_lib_dir=$("$candidate" -query QT_INSTALL_LIBS 2>/dev/null) || continue
    candidate_core=$(realpath -e -- "$qt_lib_dir/$qt_soname" 2>/dev/null) || continue
    if [[ $candidate_core == "$qt_core" ]]; then
        qmake_path=$(realpath -ms -- "$candidate")
        break
    fi
done
[[ -n $qmake_path ]] || die "Kein passendes qmake für $qt_core gefunden. Bitte QMAKE setzen."

qt_plugins=$("$qmake_path" -query QT_INSTALL_PLUGINS)
platform_plugins=()
for plugin in libqoffscreen.so libqwayland.so libqwayland-generic.so libqwayland-egl.so; do
    if [[ -f $qt_plugins/platforms/$plugin ]]; then
        platform_plugins+=("$plugin")
    fi
done

cat > "$work_dir/kmdigi.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=KMdigi
Exec=KMdigi
Icon=kmdigi
Terminal=false
Categories=Network;HamRadio;
DESKTOP

# PNG für .DirIcon direkt mitliefern, damit kein Bildwerkzeug nötig ist.
base64 --decode > "$work_dir/kmdigi.png" <<'ICON'
iVBORw0KGgoAAAANSUhEUgAAAQAAAAEAAgMAAAAhHED1AAAADFBMVEUYNEtz4swYNEpQn5twR5Tu
AAAABHRSTlP//wH/5xeKSgAAA8ZJREFUeNrtnEGOnDAQRU0jNi2xC5foXRbsyX4WSMFiwyH6ApH6
KCxbOQVSlCNwnwy2wWUw4HIxaTLxX0TEQz+Kqm+7LU0N+znqyRC6TR9jXp8HhAnAkJoDHljAxQQ8
GVo3A/DAAy4Q4BHAGIIEtD6AKwAwL2nA0w9wmwCtH+A6ARjzfwfm/wbyHZj/G8h3YH4u0l5ihBSI
JDBCCkQSjgC0/oCrADz8ARcBYIySxQMATwrg9g5oKYDrEYAHBXA5AsBIOgDwpAFuJwC0NMD1BIAH
DXD5DICgoKCgoKCgoKD/R1/f9ga2FXPebQ/sKOK82B7YUc55sz2wo4zzantgRz3n9fbAjvi7tgc+
GBBZAQUSUGwN7CgZ7r+DgXQYKJGAcmtg3wYWQPX3ADGf3y+IiOkkbq9NI2KMIHJu3C8H7qgiWAAl
YjJbAQ2qCNB5EeeoMvTzV1ZJqVFFsETAUTaAOVNZdTVCtAooUDYAOVNZdTXC+Lx6nlVXI+SrETTu
NiiNpA//SdyNMAC+w6SLsvx2B4h8w6SLskTuRhCf7UHSh7LU7gBxZ5fNIqhiZyPIRyWgavLaGZAI
C+SgavK6dzWCrBesmqir+tdxMjfiRWowUog4amcfycSBkYK5OilWswZUTV6mjhNa7aOxvl1dum6w
44P07cpCseOETlTs2XR7ql7ecUKPyc6MCKqpPOvfTblWORVDG0MvNEpv9pV0Wji0FXMwAtVZV9Jp
8dRlH2OJZoDCuo5NP9JW7MHIPM7FdqY3kMiIoAAbDue2na63Abj5FW8GqFcjqID/wIUZ5TyC5U9g
MjizAPgqoDReXScj2QJkeMB6Eu9G+bUhUtckFgsDNkuzzSPIFx4dn6wnRbxlpGhBjgCgsLhtZuV4
QU4B4G7x+3x5m6Zz1ZmnDvCwOFufziurawcXR6zkoyPsecusbGFsEEj1E6D2j6BkiX8E0oI5Rx6b
zR2iNL4oICXTl3Hkyd/c5CpoRJ8IOPbQu7DiL38jqu8F/kaURvjmbwNpxR/+RtTrh3cEOUce99ZO
HqUvIMIdldYPT/eXRcBw582PAGQ0G4w7bv3CCBKaj84ASGlGHK3ob0TlJPZPA3qaEaUVKwogodng
DICUZkRpRYoRxQbdMVodSVUcdreGBoi/0N4gKCgoKCgoKCjIUw/axz/Fb423NMAZfvn/E7RgvL6P
5QS9PCQjHNLPRG7Jen1XGb0xrqXk8BzdheQGSXqLZkvI4TFtquRGWXqrLrlZmNyuTG+YJrdsk5vG
6W3r5MZ5eus+/Y8H+P75gj9w4ChnZHSHzAAAAABJRU5ErkJggg==
ICON

for tool in linuxdeploy linuxdeploy-plugin-qt; do
    tool_image="$tool-$arch.AppImage"
    printf 'Lade %s …\n' "$tool_image"
    curl --fail --location --silent --show-error --retry 3 --output "$work_dir/$tool_image" \
        "https://github.com/linuxdeploy/$tool/releases/download/continuous/$tool_image"
    chmod +x -- "$work_dir/$tool_image"
done

# Die Build-Werkzeuge können auch ohne eingehängtes FUSE-Dateisystem laufen.
platform_list=$(IFS=';'; printf '%s' "${platform_plugins[*]}")
APPIMAGE_EXTRACT_AND_RUN=1 QMAKE="$qmake_path" PATH="$work_dir:$PATH" \
    EXTRA_PLATFORM_PLUGINS="$platform_list" LDAI_OUTPUT="$work_dir/$image_name" \
    "$work_dir/linuxdeploy-$arch.AppImage" --appdir "$app_dir" --plugin qt --output appimage \
        --executable "$rigctld" --desktop-file "$work_dir/kmdigi.desktop" --icon-file "$work_dir/kmdigi.png"

mv -fT -- "$work_dir/$image_name" "$output_dir/$image_name"
printf '\nAppImage erstellt: %s\n' "$output_dir/$image_name"
