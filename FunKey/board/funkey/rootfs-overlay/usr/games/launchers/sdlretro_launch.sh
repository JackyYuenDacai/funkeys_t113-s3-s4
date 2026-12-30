#!/bin/sh

# Launch the process in background, record the PID into a file, wait
# for the process to terminate and erase the recorded PID
adapter=/usr/lib/t113boy/sdlretro-menu.so
if [ -r "$adapter" ]; then
    T113_SDLRETRO_MENU=1 LD_PRELOAD="$adapter" /usr/games/sdlretro "$1" &
else
    /usr/games/sdlretro "$1" &
fi
game=$!
pid record "$game"
wait "$game"
pid erase
