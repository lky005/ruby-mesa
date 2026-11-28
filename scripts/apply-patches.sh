#!/bin/sh
# Apply the pinned patch series to a pristine upstream tree.
#
#   sh apply-patches.sh <tree> gl|vk
#
# <tree> must be a git checkout of the pinned upstream commit:
#   gl: Mesa 49f13b7fd40bbd5d6659c740a79b0608ae8d28ba
#   vk: JimVulkan mali-panvk 58f2c55854bd48b18df756edb11f187af9cd2fde
#
# Every patch is checked against a hard-coded sha256 before it is applied.
set -eu

TREE=${1:?usage: $0 <tree> gl|vk}
LINE=${2:?usage: $0 <tree> gl|vk}
DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$DIR/.." && pwd)

PIN_MESA=49f13b7fd40bbd5d6659c740a79b0608ae8d28ba
PIN_JV=58f2c55854bd48b18df756edb11f187af9cd2fde

SHA_P33A=50cfcdcb1d6007d5a4ba04b3566e6631490360ceb8465e556adb9c935d262579
SHA_P33B=301d3f3f9719ba5f15c419d60002db0df7489697091d3fd12459aa9b90f9621c
SHA_P35A2=c98886ec768e9bfd0ba42d15ce753d86dde66a7bf27e37b4be5651b00f876ef7
SHA_P36A=35c20fd611980a98a27ae64416b1cb8119a5edb6eac5761b262478b2365b310e

case "$LINE" in
gl)
    PIN=$PIN_MESA
    PATCHES="$REPO/patches/mesa-49f13b7-p33a.patch $REPO/patches/mesa-49f13b7-p33b.patch"
    SHAS="$SHA_P33A
$SHA_P33B"
    ;;
vk)
    PIN=$PIN_JV
    PATCHES="$REPO/patches/p35-a2.patch $REPO/patches/p36-a.patch"
    SHAS="$SHA_P35A2
$SHA_P36A"
    ;;
*)
    echo "usage: $0 <tree> gl|vk" >&2
    exit 2
    ;;
esac

if command -v sha256sum >/dev/null 2>&1; then
    hash() { sha256sum "$1" | awk '{print $1}'; }
else
    hash() { shasum -a 256 "$1" | awk '{print $1}'; }
fi

actual=$(git -C "$TREE" rev-parse HEAD)
[ "$actual" = "$PIN" ] || {
    echo "apply-patches: tree HEAD $actual != pin $PIN" >&2
    exit 3
}

i=0
for p in $PATCHES; do
    i=$((i + 1))
    want=$(printf '%s\n' "$SHAS" | sed -n "${i}p")
    got=$(hash "$p")
    [ "$got" = "$want" ] || {
        echo "apply-patches: $(basename "$p") sha256 $got != $want" >&2
        exit 4
    }
    if git -C "$TREE" apply --check --whitespace=nowarn "$p" 2>/dev/null; then
        git -C "$TREE" apply --whitespace=nowarn "$p"
    else
        # The vk patches are plain diff -ruN output; GNU patch is the fallback.
        (cd "$TREE" && patch -p1 --forward < "$p")
    fi
    echo "applied $(basename "$p")"
done
echo "apply-patches: $LINE series applied to $TREE"