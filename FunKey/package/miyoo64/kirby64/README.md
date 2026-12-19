# Kirby 64 ARM boot probe

This is a developer test for the US release. It runs locally under QEMU
user mode with the Cortex-A7 CPU model. It is separate from the Buildroot
package and never adds a game to the Startup catalog.

The test translates the verified cartridge with N64Recomp, compiles the
result as ARM hard-float C against Miyoo64's recompilation header, and
exercises the entry point. The C harness provides just the early OS services
used by this path. Threads use cooperative priorities and one-slot message
queues. A missing service stops execution with its name.

Before boot, the harness checks the generated dispatch tables for all 20
overlays, including replacement at shared addresses. During boot the first
cartridge read completes synchronously. The test passes only after thread 5
receives its completion message and the 256 bytes match the source. This
does not exercise a rendered frame, controller input, sound or game progress.
The overlay tests simulate loads separately from the boot sequence.

## Reproduce on a Linux build host

Install CMake 3.20+, a C++20 host compiler, Python 3.9+, the glibc
`arm-linux-gnueabihf-gcc` toolchain and `qemu-arm-static`. Start in this
directory. Set `ROM` to an absolute path to your own .z64 or single-game ZIP.
The script verifies the ROM, symbols and runtime header. Temporary files
including the translated code and binary are removed at the end of each run.

```sh
set -eu
src=$PWD
work=$(mktemp -d)
cd "$work"
git clone --no-checkout https://github.com/N64Recomp/N64Recomp.git recompiler
git -C recompiler checkout ffb39cdad1da5de07eaaa48bd1db4a89a7986771
git -C recompiler submodule update --init
cmake -S recompiler -B tools -DCMAKE_BUILD_TYPE=Release
cmake --build tools --target N64RecompCLI -j4
curl -fSL https://raw.githubusercontent.com/Kirby64Ret/Kirby64Syms/fb1f8776ad1d0eb0607ad8318415e8455eb2181b/NK4E.syms.toml -o NK4E.syms.toml
curl -fSL https://raw.githubusercontent.com/mr-finster/miyoo64/fe82033cb5d92e3a40d342115963ce7d929d3d2a/dr-mario-64/hh/recomp/recomp.h -o recomp.h
python3 "$src/check.py" "$ROM" --recompiler tools/N64Recomp \
    --symbols NK4E.syms.toml --header recomp.h -j4
```

The recompiler and symbol revisions follow
[Kirby64Recomp](https://github.com/Kirby64Ret/Kirby64Recomp/tree/480ed7e2a3160087bbe5f680f08e601eef7a4d69).
The ABI header comes from [Miyoo64's Dr. Mario runtime](https://github.com/mr-finster/miyoo64/tree/fe82033cb5d92e3a40d342115963ce7d929d3d2a/dr-mario-64/hh/recomp).
No desktop renderer or desktop runtime is linked.

## Optional private handheld build

The separate `native/` build runs the supplied US cartridge in the ARMv7
Miyoo64 runtime. The default Buildroot image contains the launcher mapping
only. A build produces a game-specific executable. Keep the executable,
translated sources and cartridge private and outside the repository.

Use the compiler, symbols and shell variables from the steps above.
Check out the full runtime at the same revision as the header. For a
device build, set `SDL` to an absolute directory containing `SDL/SDL.h`,
the rest of the SDL 1.2 headers, the T113 armhf `libSDL.so` and its armhf
`libasound.so.2` dependency. Symlinks to those build products work.

```sh
git clone --filter=blob:none --no-checkout https://github.com/mr-finster/miyoo64.git runtime
git -C runtime checkout fe82033cb5d92e3a40d342115963ce7d929d3d2a -- dr-mario-64/hh
python3 "$src/native/build.py" "$ROM" --recompiler tools/N64Recomp \
    --symbols NK4E.syms.toml --runtime runtime/dr-mario-64/hh --output kirby-test
python3 "$src/native/smoke.py" ./kirby-test "$ROM"
python3 "$src/native/build.py" "$ROM" --recompiler tools/N64Recomp \
    --symbols NK4E.syms.toml --runtime runtime/dr-mario-64/hh --sdl "$SDL" --output kirby64
```

The smoke test uses a disposable save. It scripts the Level 1 introduction,
movement, inhaling and swallowing. It checks the first ability icon, the
fire enemy, the background palette and audio levels, then compares save
slots across a second boot.

On a T113Boy with Miyoo64 installed, the executable belongs at
`/usr/lib/miyoo64/Kirby64/kirby64` with mode 0755. Rebuild
`/usr/games/miyoo64` from the parent package with the Buildroot compiler
and libcrypto. The launcher recognizes the US SHA-1
`6cea2d46b929a3bb347b060a77fccc83526fb855` under `/mnt/N64/`.
The in-game EEPROM lives in `/mnt/FunKey/.miyoo64/Kirby64/data/eeprom.bin`.
The display engine scales the native 320×240 frame at 4:3. The internal
resolution stays at 100 percent. Use the D-pad to move, A to jump, B to
inhale and Down to swallow. Only the opening level has been exercised.
