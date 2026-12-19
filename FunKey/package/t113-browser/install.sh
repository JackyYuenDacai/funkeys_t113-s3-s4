#!/bin/sh
set -eu
target=$1
assets=$target/usr/share/t113-browser
install -D -m 0755 netsurf/nsfb "$target/usr/bin/t113-browser"
mkdir -p "$assets"
for file in Messages adblock.css credits.html default.css favicon.png internal.css licence.html netsurf.png quirks.css welcome.html; do
    install -m 0644 "netsurf/frontends/framebuffer/res/$file" "$assets/"
done
install -m 0644 "$2/home.html" "$assets/"
install -m 0644 "$3/cacert-2025-12-02.pem" "$assets/ca-certificates.crt"
