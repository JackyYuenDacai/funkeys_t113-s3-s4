#!/bin/sh
# Run after the t113-browser Buildroot target. Work on a private copy so
# mock input cannot end up in the firmware even if the check is interrupted.
set -eu
pkg=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
out=${1:-$pkg/../../output}
out=$(cd "$out" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -Wall -Wextra -Werror "$pkg/tests/input.c" -o "$tmp/input"
"$tmp/input"
cd "$tmp"
prefix=$out/build/t113-browser-3.11/tmpusr
cp -a "$out/build/t113-browser-3.11/netsurf" .
cp "$pkg/tests/panel-mock.c" netsurf/frontends/framebuffer/panel.c
cp "$pkg/handheld.inc" "$pkg/panel.h" netsurf/frontends/framebuffer/
cp "$pkg/tests/fields.html" "$pkg/tests/chinese.html" "$out/target/usr/share/t113-browser/netsurf.png" .
# QEMU user-mode statx does not redirect absolute resource directories.
sed "s|:= /usr/share/|:= $out/target/usr/share/|" "$pkg/Makefile.config" >netsurf/Makefile.config
host=$out/host
export PATH="$prefix/bin:$host/bin:$PATH" PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
export CFLAGS="-Os -I$prefix/include -Wno-error=deprecated-declarations"
export LDFLAGS="-L$prefix/lib"
make -C netsurf -j4 TARGET=framebuffer PREFIX=/usr BUILD_CC=cc \
    CC="$host/bin/arm-linux-gcc" AR="$host/bin/arm-linux-ar" \
    PKG_CONFIG="$host/bin/pkg-config" BUILD_CFLAGS="-I$host/include" \
    BUILD_LDFLAGS="-L$host/lib -Wl,-rpath,$host/lib -lpng -lz"
timeout 20 qemu-arm-static -L "$out/target" netsurf/nsfb "file://$tmp/fields.html" <"$pkg/tests/inputs.txt"
printf 'chinese\nquit\n' | timeout 15 qemu-arm-static -L "$out/target" netsurf/nsfb "file://$tmp/chinese.html"
python3 "$pkg/tests/session.py" qemu-arm-static -L "$out/target" netsurf/nsfb
