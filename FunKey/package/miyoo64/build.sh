#!/bin/sh
# Run in a clean SDL 1.2.15 source tree. The Miyoo binaries use armhf
# glibc, while the launcher and the rest of the root filesystem use musl.
set -eu
pkg=$(CDPATH= cd "$(dirname "$0")" && pwd)
cross=${CROSS:-arm-linux-gnueabihf-}
staging=$1
lib=$2
out=$PWD/out
mkdir -p "$out/lib" "$PWD/armhf/include" "$PWD/armhf/lib"
ln -sfn "$staging/usr/include/alsa" "$PWD/armhf/include/alsa"
ln -sfn "$lib/libasound.so.2" "$PWD/armhf/lib/libasound.so"
cp "$pkg/platform.h" "$pkg/port_menu.h" "$pkg/../workbench/src/gamepad.h" src/video/dummy/
sed -i 's/#define DUMMYVID_DRIVER_NAME "dummy"/#define DUMMYVID_DRIVER_NAME "t113"/' src/video/dummy/SDL_nullvideo.c
if ! grep -q 'platform.h' src/video/dummy/SDL_nullvideo.c; then
    sed -i '/#include "SDL_nullvideo.h"/a#include "platform.h"
        /static void DUMMY_UpdateRects(_THIS, int numrects, SDL_Rect \*rects)$/,/^}/s@/\* do nothing\. \*/@panel_present(this->screen);@
        /void DUMMY_VideoQuit(_THIS)$/,/^}/s/if (this->screen->pixels/panel_close();\n\tif (this->screen->pixels/' src/video/dummy/SDL_nullvideo.c
    sed -i '/void DUMMY_PumpEvents(_THIS)$/,/^}/s@/\* do nothing\. \*/@extern void t113_pump(void); t113_pump();@' src/video/dummy/SDL_nullevents.c
fi
grep -q 'panel_present(this->screen)' src/video/dummy/SDL_nullvideo.c
grep -q 'panel_close();' src/video/dummy/SDL_nullvideo.c
if [ ! -f Makefile ]; then
    env -u CPPFLAGS -u LDFLAGS -u LIBS -u PKG_CONFIG_SYSROOT_DIR \
        CC="${cross}gcc" AR="${cross}ar" RANLIB="${cross}ranlib" \
        CFLAGS="-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -fcommon" \
        ./configure --host=arm-linux-gnueabihf --disable-static --disable-video-x11 \
        --disable-video-fbcon --disable-video-directfb --disable-video-opengl \
        --disable-oss --disable-esd --disable-pulseaudio --disable-arts --disable-nas \
        --disable-joystick --disable-cdrom --disable-video-caca --disable-video-aalib \
        --enable-video-dummy --enable-alsa --disable-alsa-shared \
        --with-alsa-prefix="$PWD/armhf/lib" --with-alsa-inc-prefix="$PWD/armhf/include"
fi
grep -q '^#define SDL_AUDIO_DRIVER_ALSA 1' include/SDL_config.h
touch src/video/dummy/SDL_nullvideo.c
make -j4
"${cross}strip" -o "$out/lib/libSDL-1.2.so.0" build/.libs/libSDL-1.2.so.0
install -m 755 "$lib/ld-linux-armhf.so.3" "$out/lib/"
