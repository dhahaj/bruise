#!/usr/bin/env bash
# Builds the Bruise LV2 plug-in, checks it the way an LV2 host loads it, and packages it.
#
#   bash scripts/build-lv2.sh            build for this machine (a Raspberry Pi itself, or x86-64 Linux)
#   bash scripts/build-lv2.sh --arm64    cross-compile on x86-64 for 64-bit ARM (Raspberry Pi OS 64-bit)
#
# Options:
#   --juce DIR        use a local JUCE 9 checkout instead of downloading JUCE 9.0.6
#   --build-dir DIR   build folder (default build-lv2 or build-lv2-arm64)
#   --no-check        skip the plug-in check (it needs qemu-user when cross-compiling)
#
# Needs cmake, pkg-config and a C++17 compiler with its binutils (build-essential), or for --arm64
# g++-aarch64-linux-gnu, which brings the ARM binutils, and qemu-user.
# Writes dist/bruise-lv2_<version>_<arch>.deb and dist/Bruise-<version>-lv2-linux-<arch>.tar.gz.

set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cross=0
juce=""
build=""
check=1

while [ $# -gt 0 ]; do
    case "$1" in
        --arm64) cross=1 ;;
        --juce) juce=$(cd "$2" && pwd); shift ;;
        --build-dir) build=$2; shift ;;
        --no-check) check=0 ;;
        -h|--help) sed -n '2,14p' "$0"; exit 0 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

say() { printf '\n== %s ==\n' "$*"; }
fail() { echo "ERROR: $*" >&2; exit 1; }

version=$(sed -n 's/^project(Bruise VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
[ -n "$version" ] || fail "can't read the version from CMakeLists.txt"

cmake_args=(-DCMAKE_BUILD_TYPE=Release -DBRUISE_LV2_ONLY=ON)
[ -n "$juce" ] && cmake_args+=("-DBRUISE_JUCE_DIR=$juce")
command -v ninja > /dev/null && cmake_args+=(-G Ninja)

run=()
tools=""   # prefix of the binutils that match the target: the cross compiler brings its own
if [ $cross = 1 ]; then
    tools=aarch64-linux-gnu-
    arch=arm64
    build=${build:-$root/build-lv2-arm64}
    cmake_args+=("-DCMAKE_TOOLCHAIN_FILE=$root/cmake/aarch64-linux-gnu.cmake")
    if command -v qemu-aarch64 > /dev/null; then
        run=(qemu-aarch64 -L /usr/aarch64-linux-gnu)
        cmake_args+=("-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-aarch64;-L;/usr/aarch64-linux-gnu")
    elif [ $check = 1 ]; then
        fail "qemu-aarch64 not found: install qemu-user, or pass --no-check and run the check on the Pi"
    fi
else
    case "$(uname -m)" in
        x86_64) arch=amd64 ;;
        aarch64|arm64) arch=arm64 ;;
        *) arch=$(uname -m) ;;
    esac
    build=${build:-$root/build-lv2}
fi

# Check for every tool now rather than after a long build.
need() { command -v "$1" > /dev/null || fail "$1 not found: install $2"; }
need cmake cmake
need pkg-config pkg-config
if [ $cross = 1 ]; then
    need aarch64-linux-gnu-g++ g++-aarch64-linux-gnu
    need aarch64-linux-gnu-readelf "g++-aarch64-linux-gnu (it brings binutils-aarch64-linux-gnu)"
    need aarch64-linux-gnu-strip "g++-aarch64-linux-gnu (it brings binutils-aarch64-linux-gnu)"
else
    need readelf "binutils (or build-essential)"
    need strip "binutils (or build-essential)"
fi
need dpkg-deb "dpkg (this script packages for Debian-based systems: Raspberry Pi OS, Ubuntu, Debian)"

say "Configuring ($arch, version $version)"
cmake -S "$root" -B "$build" "${cmake_args[@]}"

say "Building"
cmake --build "$build" --parallel

bundle="$build/lv2/bruise.lv2"
so="$bundle/bruise.so"

if [ $check = 1 ]; then
    say "Checking the plug-in like an LV2 host"
    "${run[@]}" "$build/BruiseLV2Check" "$bundle"
fi

say "Checking the binary"
exports=$("${tools}readelf" --dyn-syms -W "$so" | awk '$5 == "GLOBAL" && $7 != "UND" { print $8 }' | sort -u | tr '\n' ' ')
[ "$exports" = "lv2_descriptor " ] || fail "bruise.so should export only lv2_descriptor, not: $exports"
echo "exports only lv2_descriptor"
needed=$("${tools}readelf" -d "$so" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | tr '\n' ' ')
echo "needs: $needed"
for lib in $needed; do
    case "$lib" in
        libc.so.6|libm.so.6|ld-linux-*.so.*|libdl.so.2|libpthread.so.0|librt.so.1) ;;
        *) fail "bruise.so needs $lib, which a plain Raspberry Pi OS may not have" ;;
    esac
done
glibc=$("${tools}readelf" -V -W "$so" | grep -o 'GLIBC_[0-9][0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -n 1) || true
[ -n "$glibc" ] || fail "can't tell which glibc bruise.so needs"
echo "needs glibc $glibc or newer (Raspberry Pi OS Bookworm has 2.36)"

say "Packaging"
dist="$root/dist"
mkdir -p "$dist"
stage="$build/package"
rm -rf "$stage"

# Debian package: installs the bundle in /usr/lib/lv2, where PiPedal looks.
debroot="$stage/deb"
DESTDIR="$debroot" cmake --install "$build" --prefix /usr --component lv2 --strip > /dev/null
mkdir -p "$debroot/DEBIAN"
size=$(du -sk "$debroot/usr" | cut -f1)
cat > "$debroot/DEBIAN/control" << EOF
Package: bruise-lv2
Version: $version
Architecture: $arch
Maintainer: Stray Voltage <noreply@strayvoltage.invalid>
Depends: libc6 (>= $glibc)
Section: sound
Priority: optional
Installed-Size: $size
Description: Bruise blues overdrive pedal (LV2 plug-in)
 A two-mode blues overdrive pedal modelled transistor by transistor, for
 PiPedal and other LV2 hosts: mono in and out, Gain, Tone and Level knobs,
 the Standard / Custom mode switch, input and output trims, a Quality
 choice that fits the circuit to the computer's speed, and 12 factory
 presets.
EOF
find "$debroot" -type d -exec chmod 755 {} +
find "$debroot/usr" -type f -exec chmod 644 {} +
chmod 755 "$debroot/usr/lib/lv2/bruise.lv2/bruise.so"
deb="$dist/bruise-lv2_${version}_${arch}.deb"
dpkg-deb -Zxz --root-owner-group --build "$debroot" "$deb" > /dev/null
echo "$deb"

# Archive: the bundle to copy by hand, plus the check tool.
name="Bruise-$version-lv2-linux-$arch"
tardir="$stage/$name"
mkdir -p "$tardir"
cp -r "$debroot/usr/lib/lv2/bruise.lv2" "$tardir/"
cp "$build/BruiseLV2Check" "$tardir/bruise-lv2-check"
"${tools}strip" "$tardir/bruise-lv2-check"
cp "$root/lv2/INSTALL.txt" "$tardir/"
tar -C "$stage" --owner=0 --group=0 -czf "$dist/$name.tar.gz" "$name"
echo "$dist/$name.tar.gz"
