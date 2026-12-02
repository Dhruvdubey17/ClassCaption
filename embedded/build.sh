#!/usr/bin/env bash
# Builds the QEMU aarch64 image with Buildroot, into <work-dir>/output. Needs Linux; on a Mac, run
# it in a Debian container (see "Embedded Linux" in the README). The first build takes an hour or
# more. Only committed code goes into the image.
#   embedded/build.sh <work-dir>
set -euo pipefail

readonly BUILDROOT_VERSION=2026.02.3
readonly BUILDROOT_SHA256=5a59e7501b0b4ec52c41f4bfa79412320e0b37eae5f719605a258e8d0c6fc7fb

repo="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$1"
work="$(cd "$1" && pwd)"
buildroot="$work/buildroot-$BUILDROOT_VERSION"
output="$work/output"
git() { command git -c safe.directory='*' "$@"; }
# Containers build as root, which a few GNU configure scripts refuse unless told it's on purpose.
if [[ $EUID -eq 0 ]]; then
    export FORCE_UNSAFE_CONFIGURE=1
fi

if [[ ! -d "$buildroot" ]]; then
    tarball="$work/buildroot-$BUILDROOT_VERSION.tar.xz"
    curl -fL --retry 3 -o "$tarball" "https://buildroot.org/downloads/buildroot-$BUILDROOT_VERSION.tar.xz"
    echo "$BUILDROOT_SHA256  $tarball" | sha256sum -c -
    tar -xJf "$tarball" -C "$work"
fi

# Buildroot copies a local package's whole source tree, so hand it the committed code with
# whisper.cpp instead of the working tree with its build folders and models.
src="$output/classcaption-src"
rm -rf "$src"
mkdir -p "$src"
git -C "$repo" archive HEAD | tar -x -C "$src"
git -C "$repo/third_party/whisper.cpp" archive --prefix=third_party/whisper.cpp/ HEAD |
    tar -x -C "$src"

make -C "$buildroot" O="$output" BR2_EXTERNAL="$repo/embedded" classcaption_qemu_aarch64_defconfig
# classcaption-rebuild copies the fresh source tree in again; Buildroot otherwise copies it once.
make -C "$buildroot" O="$output" classcaption-rebuild all
