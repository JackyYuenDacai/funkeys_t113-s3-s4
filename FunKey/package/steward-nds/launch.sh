#!/bin/sh
# Keep the pinned core and glibc on read-only root. Never preload glibc
# into BusyBox or other emulators. Store settings and saves on the SD.
set -eu
bin=/usr/games/drastic
lib=$bin/hack/lib
loader=$lib/ld-linux-armhf.so.3
data=/mnt/FunKey/drastic
export SDL_VIDEODRIVER=NDS NDS_FB=/dev/fb0
# The board's 5.4 framebuffer driver exports its own DMA-BUF reference.
# Closing it after a failed G2D probe breaks the next /dev/fb0 mapping.
export NDS_SCALE="${NDS_SCALE:-fit}" NDS_G2D=0 NDS_DEBUG_LEVEL="${NDS_DEBUG_LEVEL:-ERROR}"
for path in /sys/class/input/event*; do
    [ -r "$path/device/name" ] || continue
    case "$(cat "$path/device/name")" in
        touch_sub_dev) export NDS_TOUCH="${NDS_TOUCH:-/dev/input/${path##*/}}" ;;
        *PMHID*|*pmhid*|*Keyboard*) export NDS_INPUT="${NDS_INPUT:-/dev/input/${path##*/}}" ;;
    esac
done
export NDS_INPUT="${NDS_INPUT:-/dev/input/event0}"
case "${1:-}" in
    --check)
        [ -x /lib/ld-linux-armhf.so.3 ] || exit 1
        "$loader" --library-path "$lib" --preload "$lib/libdtr.so" --list "$bin/drastic"
        echo "Display $NDS_FB, keypad $NDS_INPUT, touch ${NDS_TOUCH:-none}"
        [ -r "$NDS_FB" ] && [ -w "$NDS_FB" ] && [ -r "$NDS_INPUT" ] || exit 1
        exit 0 ;;
    --panel-test) exec "$loader" --library-path "$lib" "$bin/panel-test" ;;
    /*) ;;
    *) echo "Expected an absolute .nds ROM path" >&2; exit 1 ;;
esac
[ "$#" = 1 ] && [ -r "$1" ] && [ -f "$1" ] || exit 1
grep -qs ' /mnt ' /proc/mounts || exit 1
mkdir -p "$data/backup" "$data/savestates" "$data/config" "$data/hack"
for f in drastic.cfg drastic.cf2; do
    if [ ! -e "$data/config/$f" ]; then cp "$bin/config/$f" "$data/config/$f"; fi
done
# FAT does not support symbolic links. Assemble the relative paths expected
# by the core on tmpfs, with links to persistent save/config directories.
run=/run/t113-nds
mkdir -p "$run/hack"
for f in backup savestates config; do ln -sfn "$data/$f" "$run/$f"; done
for f in system drastic_logo_0.raw drastic_logo_1.raw game_database.xml; do
    ln -sfn "$bin/$f" "$run/$f"
done
for f in "$bin"/hack/*; do ln -sfn "$f" "$run/hack/${f##*/}"; done
ln -sfn "$data/hack/hack.cfg" "$run/hack/hack.cfg"
cd "$run"
export HOME="$PWD"
# Execute the core as the main ELF. Invoking ld.so as the executable
# can place the heap inside DraStic's fixed low-address DS mapping.
# Give the core its native 44.1 kHz buffer without changing the system mixer.
if [ "${NDS_AUDIO:-auto}" != system ] && [ -z "${ALSA_CONFIG_PATH:-}" ] &&
   [ -r "$bin/t113boy-alsa.conf" ] && [ -d /proc/asound/audiocodec ] &&
   grep -qs 'Soft Volume Master' /etc/asound.conf; then
    export ALSA_CONFIG_PATH="$bin/t113boy-alsa.conf"
fi
export LD_LIBRARY_PATH="$lib" LD_PRELOAD="$lib/libdtr.so"
exec "$bin/drastic" "$1"
