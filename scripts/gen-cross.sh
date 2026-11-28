#!/bin/sh
# Generate the meson iOS cross file from the template.
#
#   ROOT=<toolchain root> SDK_PATH=<iOS SDK> sh gen-cross.sh
#
# Defaults:
#   ROOT       = <repo>/toolchain
#   SDK_PATH   = $(xcrun --sdk iphoneos --show-sdk-path)
#   LLVM_CONFIG= $ROOT/llvm/bin/llvm-config
#   PKG_CONFIG = $ROOT/hostdeps/bin/pkg-config
set -eu

DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$DIR/.." && pwd)
ROOT=${ROOT:-$REPO/toolchain}
SDK_PATH=${SDK_PATH:-$(xcrun --sdk iphoneos --show-sdk-path)}
LLVM_CONFIG=${LLVM_CONFIG:-$ROOT/llvm/bin/llvm-config}
PKG_CONFIG=${PKG_CONFIG:-$ROOT/hostdeps/bin/pkg-config}

for f in "$SDK_PATH" "$LLVM_CONFIG" "$PKG_CONFIG"; do
    [ -e "$f" ] || { echo "gen-cross: missing $f" >&2; exit 2; }
done

sed -e "s|@SDK_PATH@|$SDK_PATH|g" \
    -e "s|@LLVM_CONFIG@|$LLVM_CONFIG|g" \
    -e "s|@PKG_CONFIG@|$PKG_CONFIG|g" \
    "$DIR/ios-arm64-cross.txt.in" > "$DIR/ios-arm64-cross.txt"
echo "wrote $DIR/ios-arm64-cross.txt"