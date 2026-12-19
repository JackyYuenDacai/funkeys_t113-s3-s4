#!/bin/sh
# Run from any directory to regenerate both T113 image inputs.
set -eu
cd "$(dirname "$0")/../../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=c99 -Wall -Werror FunKey/package/workbench/tools/boot-logo.c -o "$tmp/brand"
"$tmp/brand" >"$tmp/pixels"
test "$(wc -c <"$tmp/pixels")" -eq 307200
for tree in Recovery FunKey; do
    f=$tree/board/allwinner-generic/sun8i-t113/bin/boot-resource.fex
    # The T113 factory resource stores this bitmap contiguously at 42496.
    # Refuse to patch a different filesystem or bitmap layout.
    { head -c 42566 "$f"; tail -c +349767 "$f"; } >"$tmp/layout"
    test "$(sha256sum "$tmp/layout" | cut -d' ' -f1)" = 29f00c12d326b07a5c25a2053ed7b6ff17df1a2c1817e2514323eb1299cbaf35
    dd if="$tmp/pixels" of="$f" bs=1 seek=42566 conv=notrunc status=none
done
