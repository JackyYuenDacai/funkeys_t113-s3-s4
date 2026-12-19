#!/bin/bash
set -eu
src=$(dirname "$(realpath "$0")")
cc=arm-linux-gnueabihf-gcc
cpu=(-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard)
flags=(-O2 -g -ffunction-sections -fdata-sections -fwrapv -fno-strict-aliasing -fno-pie -ffp-contract=off -DNDEBUG -D_GNU_SOURCE -fno-math-errno)
port=(-funsigned-char -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 -DPORT=1 -DDRM=1 -DHH_PORT_LAYER=1 -DHH_XRAM=1 -DPORT_GE_RAWCC=1 -Ihh/include -Ihh/include/ultra -Ihh/kit/platform -Ihh -Ihh/gfx -Ihh/audio -Ihh/recomp -include hh/include/hh_game.h)
files=(hh/{hh_boot,hh_os,hh_hw,hh_input,hh_plat,hh_gfx,hh_recomp,hh_sprof}.c hh/gfx/{gfx_cc,gfx_pc,gfx_soft}.c hh/audio/{hh_mixer,hh_aspmain}.c hh/kit/platform/{savestate,hh_priority}.c)
libs=(-lm -lpthread -lrt)
target=${1:-test}
if [ "$target" = test ]; then
  port+=(-DTARGET_HANDHELD=1 -DHANDHELD=1 -DTARGET_PC=1 -DHH_NO_SDL=1)
  files+=(hh/gfx/gfx_null.c hh/audio/hh_audio_null.c)
else
  port+=(-DTARGET_HANDHELD=1 -DHANDHELD=1 -DTARGET_MIYOO=1 -DMIYOO=1 -D_FILE_OFFSET_BITS=64 -Isdl -Isdl/SDL -D_REENTRANT)
  files+=(hh/gfx/gfx_sdl12.c hh/audio/hh_audio_sdl.c hh/kit/platform/{miyoo_worker,miyoo_menu,miyoo_remap,miyoo_sleepsave,miyoo_clock}.c)
  libs+=(-Lsdl -lSDL -Wl,-rpath-link,sdl)
fi
mkdir -p "$target"
jobs=()
for file in "${files[@]}";do
 out=$target/$(basename "$file" .c).o
 if [[ "$file" -nt "$out" || "$0" -nt "$out" ]];then
  signed=()
  [[ $file == hh/gfx/* || $file == hh/audio/* || $file == hh/kit/* ]] && signed=(-fsigned-char)
  "$cc" "${cpu[@]}" "${flags[@]}" "${port[@]}" "${signed[@]}" -w -c "$file" -o "$out" &
  jobs+=("$!")
 fi
done
for job in "${jobs[@]}";do wait "$job";done
"$cc" "${cpu[@]}" -c hh/hh_ctx.S -o "$target/ctx.o"
"$cc" "${cpu[@]}" "${flags[@]}" -I. -Ifuncs -Ihh -c "$src/runtime.c" -o "$target/runtime.o"
"$cc" "${cpu[@]}" -no-pie -Wl,--gc-sections -o "$target/kirby64" "$target"/*.o obj/*.o "${libs[@]}"
