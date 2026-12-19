# Miyoo64 on T113Boy

Open **Games → Browse ROMs → Nintendo 64** in Startup. Copy extracted US ROMs
into the shared `N64/` folder. Each of the 16 ports needs a specific revision.
The folder's README lists the canonical hashes. ZIP archives stay hidden.
The scanner uses extensions for speed. The launcher verifies the file content
at launch, accepting z64, v64 and n64 byte order regardless of the file name.

The first launch can take longer while a game prepares its assets. Saves,
controls and caches are under `FunKey/.miyoo64/<port>/`. Use the controller
Menu button for the port's controls and saves. The system menu can pause or
return to Startup. Save in-game before exiting. These native ports manage
their own save slots independently of PicoArch.

## Building and testing

The FunKey defconfig enables `BR2_PACKAGE_MIYOO64`. It depends on the private
glibc runtime of steward-nds, an arm-linux-gnueabihf cross compiler, and Python 3.
With the normal Buildroot output configured, run from the repository root

    make -C FunKey/output miyoo64
    make -C FunKey/output workbench-rebuild

The Buildroot package pins [Miyoo64 1.6.1](https://github.com/mr-finster/miyoo64/releases/tag/1.6.1)
and SDL 1.2.15. The launcher uses the system musl toolchain. Only the private
video and audio backend uses the glibc toolchain. The fixed program list
excludes the original device-specific start scripts. Keep the launcher's
clock overrides in place. The board's CPU governor stays in control.

When updating the release, check each folder, executable, environment prefix,
ROM hash and data directory against upstream. Install to a test system and
check the loader's dependencies for every program. Check controller reconnects,
page flips, audio, native saves and return to Startup with separate test data.
Verify an unsupported revision returns status 43 without executing a port.
Do not commit ROMs, generated game assets or binaries.

## Adding a new title

A mapping in `ports.inc` needs a corresponding runnable ARM port. For example,
[Dr. Mario 64](https://github.com/mr-finster/miyoo64/tree/main/dr-mario-64)
uses static recompilation and software graphics. A candidate for Kirby 64
is to test the [US game configuration](https://github.com/Kirby64Ret/Kirby64Recomp/blob/dev/NK4E.toml)
and symbols against that runtime. This requires adapting the thread scheduler,
overlay loading, display lists, audio tasks and cartridge saves. The desktop
[Kirby64Recomp build](https://github.com/Kirby64Ret/Kirby64Recomp/blob/dev/CMakeLists.txt)
uses RT64. The [HALBERD PC build](https://github.com/JR3DFUL/HALBERD/blob/main/Makefile.pc)
targets a 64-bit host. Neither is included in this package.

Start with an isolated test of boot and the first displayed title frame. Check
the transition into a level, controller input, sound, save/reload and memory
usage on the board before adding the game to the supported list.
