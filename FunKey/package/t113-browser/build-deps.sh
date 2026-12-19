#!/bin/sh
# Build private static libraries without changing the firmware's shared ABI.
set -eu
prefix=$PWD/tmpusr
export CC="$1" AR="$2" PKG_CONFIG="$3"
export CFLAGS="-Os -ffunction-sections -fdata-sections"
host=$("$CC" -dumpmachine)
(
    cd openssl-3.5.6
    ./Configure linux-armv4 no-shared no-tests no-module no-apps no-docs \
        --prefix="$prefix" --libdir=lib --openssldir=/etc/ssl
    make build_libs
    make install_dev
)
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
export CPPFLAGS="-I$prefix/include" LDFLAGS="-L$prefix/lib"
build_lib() (
    source=$1
    shift
    cd "$source"
    ./configure --host="$host" --prefix="$prefix" --enable-static --disable-shared "$@"
    case "$source" in
        curl-*)
            make -C lib install
            make -C include install
            mkdir -p "$prefix/lib/pkgconfig"
            cp libcurl.pc "$prefix/lib/pkgconfig/"
            ;;
        *) make install ;;
    esac
)
build_lib curl-8.19.0 --with-openssl="$prefix" --without-libpsl --without-nghttp2 \
    --without-brotli --without-zstd --disable-ldap --disable-ldaps --disable-manual \
    --disable-docs --disable-libcurl-option --disable-ftp --disable-file --disable-gopher \
    --disable-imap --disable-mqtt --disable-pop3 --disable-rtsp --disable-smb \
    --disable-smtp --disable-telnet --disable-tftp --disable-dict \
    --with-ca-bundle=/usr/share/t113-browser/ca-certificates.crt
build_lib libwebp-1.6.0 --disable-libwebpmux --disable-libwebpdemux --disable-extras \
    --disable-sdl --disable-png --disable-jpeg --disable-tiff --disable-gif
