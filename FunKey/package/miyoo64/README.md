# Miyoo64 on T113Boy

Open **Games → Browse ROMs → Nintendo 64** in Startup. Copy extracted US ROMs
into the shared `N64/` folder. Each of the 16 bundled ports needs a specific revision.
The folder's README lists the canonical hashes. ZIP archives stay hidden.
The scanner uses extensions for speed. The launcher verifies the file content
at launch, accepting z64, v64 and n64 byte order regardless of the file name.

The first launch can take longer while a game prepares its assets. Saves,
controls and caches are under `FunKey/.miyoo64/<port>/`. Press **Menu** on
the handheld or **PS** on a DualShock 4 to open the T113Boy game menu.
Resume there or return to Startup. The game ignores menu buttons until you
release them. Save in-game before exiting. These native ports manage their
own saves independently of PicoArch.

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

To test Menu and PS button handling on a Linux host, run from this folder

    cc -std=gnu11 -Wall -Wextra -I../workbench/src tests/menu.c -o /tmp/miyoo64-menu-test
    /tmp/miyoo64-menu-test

The test substitutes a child process for Startup. It checks repeat presses,
key releases, loader environment isolation and nonblocking child cleanup.

## Adding a new title

A mapping in `ports.inc` needs a corresponding runnable ARM port. For example,
[Dr. Mario 64](https://github.com/mr-finster/miyoo64/tree/main/dr-mario-64)
uses static recompilation and software graphics. The optional [Kirby 64 US port](kirby64/README.md#optional-private-handheld-build)
uses a separate local build. The launcher returns the unsupported-game
status if its executable is absent. The release archive and its 16 bundled
programs remain unchanged.
