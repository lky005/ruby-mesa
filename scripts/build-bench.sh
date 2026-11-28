#!/bin/bash
# Build the PanVK smoke apps for iOS.
#
#   MESA_DIR=<jimvulkan tree with patches> bash build-bench.sh vkbench 1080x2400
#   MESA_DIR=<jimvulkan tree with patches> bash build-bench.sh vkcube3d
#
# Environment:
#   MESA_DIR   patched JimVulkan tree (required; include/ is used)
#   SDK_PATH   iOS SDK (default: xcrun --sdk iphoneos --show-sdk-path)
set -e
set -u

DIR=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$DIR/.." && pwd)
MESA_DIR=${MESA_DIR:?set MESA_DIR to the patched JimVulkan tree}
SDK_PATH=${SDK_PATH:-$(xcrun --sdk iphoneos --show-sdk-path)}

APP=${1:-vkbench}
case "$APP" in
vkbench)
  SPEC=${2:-1080x2400}
  W=${SPEC%%x*}; H=${SPEC##*x}
  OUT="vkbench-${W}x${H}"
  EXTRA="-DSWFB_W=$W -DSWFB_H=$H"
  SRC="$REPO/examples/vkbench.c"
  ;;
vkcube3d)
  OUT="vkcube3d"
  EXTRA=""
  SRC="$REPO/examples/vkcube3d.c"
  ;;
*)
  echo "usage: $0 [vkbench [WxH] | vkcube3d]" >&2
  exit 2
  ;;
esac

xcrun --sdk iphoneos clang -target arm64-apple-ios15.0 -isysroot "$SDK_PATH" \
  -I "$MESA_DIR/include" -I "$REPO/examples" -O2 $EXTRA \
  -o "$OUT" "$SRC" \
  -framework IOKit -framework CoreFoundation -framework IOSurface \
  -Wl,-platform_version,ios,15.0,18.0
codesign --force --sign - "$OUT"
ls -l "$OUT"