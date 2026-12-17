#!/bin/sh
set -eu
out=$1/drastic
mkdir -p "$1"
tar -xzf build/t113/nds-t113-armhf.tar.gz -C "$1"
lib=$out/hack/lib
for f in ld-linux-armhf.so.3 libc.so.6 libm.so.6 libdl.so.2 librt.so.1 libpthread.so.0 libgcc_s.so.1 libstdc++.so.6; do
    install -m 755 "$("${CROSS}gcc" -print-file-name="$f")" "$lib/$f"
done
for f in libasound.so.2 libfreetype.so.6 libbrotlicommon.so.1 libbrotlidec.so.1; do
    install -m 644 "armhf/usr/lib/arm-linux-gnueabihf/$f" "$lib/$f"
done
for f in libz.so.1 libbz2.so.1.0 libpng16.so.16; do
    install -m 644 "assets/mini/hack/lib/$f" "$lib/$f"
done
for dep in libasound2 libfreetype6 libbrotli1; do
    install -m 644 "armhf/usr/share/doc/$dep/copyright" "$out/$dep-copyright"
done
