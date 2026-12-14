#!/bin/bash
set -euo pipefail
# Pinned libvpx v1.15.2; software VP9 fallback for USM on devices where
# VideoToolbox does not expose a VP9 decode session.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
REV=d168454ecd099805c675d4a98c66f4891373302a
DEST="$ROOT/third_party/libvpx"
if [ -f "$DEST/install/lib/libvpx.a" ] && [ -f "$DEST/install/include/vpx/vpx_decoder.h" ]; then
    exit 0
fi
mkdir -p "$DEST/src" "$DEST/build" "$DEST/install"
curl --fail --location --retry 3 \
    "https://codeload.github.com/webmproject/libvpx/tar.gz/${REV}" \
    -o "$DEST/libvpx.tar.gz"
tar -xzf "$DEST/libvpx.tar.gz" --strip-components=1 -C "$DEST/src"
cd "$DEST/build"
export SDKROOT="$(xcrun --sdk iphoneos --show-sdk-path)"
CC="$(xcrun --sdk iphoneos --find clang)" \
AR="$(xcrun --sdk iphoneos --find ar)" \
"$DEST/src/configure" --target=arm64-darwin-gcc \
    --prefix="$DEST/install" --extra-cflags="-arch arm64 -miphoneos-version-min=15.0 -isysroot $SDKROOT" \
    --disable-examples --disable-unit-tests --disable-tools \
    --disable-install-bins --disable-install-docs \
    --disable-vp8 --disable-vp9-encoder --enable-vp9-decoder \
    --disable-shared --enable-static --enable-pic
make -j"$(sysctl -n hw.ncpu)"
make install
test -s "$DEST/install/lib/libvpx.a"
