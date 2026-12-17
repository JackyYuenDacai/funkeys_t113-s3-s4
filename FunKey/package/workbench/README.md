# FunKey Workbench

The T113 startup screen runs after assembly tests and before Instant Play.
It uses the bundled LVGL 8 sources, Linux evdev and a single 1080 × 32
RGB565 drawing strip. It reads the visible framebuffer offset and stride
without changing the display mode. The strip uses 67.5 KiB and the LVGL
pool reserves 128 KiB. Other memory includes the capture buffers, log rows,
program code and stack.

## Getting around

Use the D-pad to move, A to select and B to go back. Start opens All Tools
from the home screen. On a touchscreen, tap a tile or use the arrow, A
and B buttons at the bottom of a tool. Tap the color bars to exit.

**Games** opens the ROM library. **Games → Classic launcher** leaves
Workbench and runs the original frontend. When a saved session is pending,
**Resume Instant Play** takes its place so the session is preserved.
**Settings → Classic** starts the original sequence at boot. Hold Start or keep
a finger on the screen through the end of boot to enter Workbench once.
The setting lives in `/mnt/FunKey/workbench/games-first`. If fb0 is
incompatible, no suitable input is available, or the last input disappears,
boot continues to the existing launcher. Menu or Esc also exits.

## ROMs and emulators

1. Choose **Games → Browse ROMs**, a system, and a title. Each system shows
   its folder. The list includes subfolders. Left and right page through a
   long list. Choose **Search titles** or press Start for the alphabet and
   number keypad. Select **Find** or press Start to filter. To reset the
   filter, select **Clear** and **Find**. Reopen the system to rescan it.
2. Open **Choose emulator** to see the compatible standalone programs and
   PicoArch cores. Missing programs appear with their expected paths.
   Select an installed one, then **Play**. Only the Linux build runs an
   emulator. Workbench releases its input devices and framebuffer while
   the game runs, then reopens them and restores the list on return.
3. **Use as system default** remembers the choice for future ROMs. **Games
   → Emulators** lets you change it without opening a ROM. Automatic picks
   the first installed match for that file type. Recent titles prefer the
   last emulator used if it remains available.

The library keeps up to 64 favorites, 12 recent titles and system defaults
in `/mnt/FunKey/workbench/library.tsv`. It stores IDs and relative paths.
If storage is unavailable it falls back to session memory. A scan indexes
one system at a time, up to 16 levels of subfolders, 16,384 files and 1 MiB
of filenames. A partial listing is marked in the header.

The [catalog](src/catalog.c) maps 16 system folders, including
`/mnt/Game Boy Advance`, `/mnt/PS1` and `/mnt/NDS`. Use the matching
folder for ambiguous extensions such as ZIP or BIN. The Linux launcher uses
fixed executables under `/usr/games` and checks for PicoArch cores in
`/mnt/FunKey/.sdlretro/cores` and `/mnt/Libretro/cores`. Install only trusted
cores because they execute native code. The catalog checks installed files
and format compatibility. BIOS files and emulator dependencies still need
to be present. No ROMs or emulator binaries are bundled with Workbench.

## Windows simulator

Open **FunKey-Workbench.exe** in a writable folder on 64-bit Windows 10
or 11. It creates a private `mock-sd` folder beside the executable only
on first use. Its 29 fictional titles and emulator entries are empty
files. PC launches show the selected ROM, program and core. The simulator
uses the same LVGL renderer and controller as the device, simulates bus
traffic and never executes the mock files. Favorites, recents and emulator
choices persist inside the mock card. Debug logs and boot preferences
stay in memory.

| Control | PC input |
| --- | --- |
| Move or page | Arrow keys or click the on-screen controls |
| Select | Enter, A or a click |
| Back | Escape, Backspace or B |
| Start | Space or S |

Try **Games → Browse ROMs → Game Boy Advance → Alpine Run → Choose emulator**.
Switch between native gpSP and PicoArch, then select Play. Nintendo DS
demonstrates a missing emulator. For custom listings, add filenames under
the matching `mock-sd/mnt` folder. You never need to copy a real ROM.

To rebuild from the repository root with MinGW GCC, CMake 3.20 or later,
and Ninja on PATH, run the following PowerShell command. It builds the
program, runs the headless tests and copies the standalone executable
to `FunKey/package/workbench/pc/dist/`. The build and sample files are
excluded from version control.

```powershell
& .\FunKey\package\workbench\pc\build.ps1
```

Run `FunKey-Workbench.exe --self-test` against the unmodified demo layout
to test the complete selection and mock launch flow without opening a window.

## Interface tools

| Tool | Operation |
| --- | --- |
| CAN Debug | Read classic SocketCAN frames, inspect timestamps and standard or extended IDs, set an exact numeric ID filter, pause and save. |
| Serial Debug | Select an available port and 8N1 baud rate. Toggle ASCII and hex. Review a short hex command before sending. |
| I2C Tools | List kernel-registered buses, devices, addresses and drivers without probing the bus. |
| GPIO | Inspect line names, directions and reported owners without requesting or driving pins. AL means active low. A missing owner does not establish that a pin is safe to use. |
| Logs | Browse text CAN captures and binary serial captures. The serial preview displays bytes in hex. |
| All Tools | Includes boot framebuffer details, recent DISP2 kernel messages, system information, color bars and button testing. |

In either debug tool, move up or down to choose a field. Left and right
change its value. Select **Rescan ports** after attaching an adapter.
Choose **Open monitor** and press A. In the monitor, A pauses or resumes,
and B or Start opens the menu. While paused, incoming data is discarded
and up/down scrolls the retained capture. Left/right opens the CAN filter
editor or switches the serial display format.

* **CAN** uses the detected Linux interface name. The board DTS enables
  CAN1 on PB4/PB5. Check the board routing and transceiver before use.
  Opening a running interface keeps its current bus mode. Starting a down
  controller requires confirmation and requests listen-only mode at
  125, 250, 500 or 1000 kbit/s. The link stays up after disconnect.
  Workbench never sends CAN frames. A filter affects new frames only.
* **Serial** reserves ttyS0 for the boot console, ttyS1 for Bluetooth,
  and other active consoles. The board disables UART2 and UART3. Use a
  supported USB adapter on a connected host port or a separately enabled
  spare UART. The kernel configuration includes CDC ACM, CH341, CP210x,
  FTDI and PL2303. In **Send hex bytes**, left/right moves the cursor and
  up/down edits a digit. A reviews the bytes through the cursor, up/down
  selects Send, then A confirms. Cancel is selected initially.
* **Save** writes a snapshot of the last 256 CAN frames or 8192 serial RX
  bytes under `/mnt/FunKey/workbench/logs/`. The SD data partition must be
  mounted. Save before leaving the tool or opening another port. A busy
  bus can overrun a bounded capture. Check the system clock before using
  timestamps to correlate data across boots.

## Build and verify

The FunKey defconfig enables `BR2_PACKAGE_WORKBENCH`. For a fresh Linux
build with the project SDK prerequisites, run `make sdk image` from the
repository root. For an existing output tree, regenerate the FunKey
configuration and rebuild both the Linux kernel and root filesystem so the
new drivers and startup hook ship together. The executable installs to
`/usr/bin/funkey-workbench`.

To run the isolated tests from the repository root with CMake 3.13 or newer,
use the following commands. The tests use a memory flush callback and
mocked ports. Linux also runs storage, pseudo-terminal, display parser and
SocketCAN tests. The latter skips socket filter checks if unavailable.

```sh
cmake -S FunKey/package/workbench -B /tmp/funkey-wb -DWB_HOST_TEST=ON
cmake --build /tmp/funkey-wb
(cd /tmp/funkey-wb && ctest --output-on-failure)
```

On hardware, check touch and D-pad navigation, the Games fallback, and
opening the panel with Start on the following boot. Confirm UART0 and
UART1 are reserved, test a USB serial loopback, and compare captured CAN
frames against a known transmitter on an isolated test bus. Reopen a saved
capture in Logs. Use the [display handoff checks](../../../DISP2_HANDOFF.md)
to verify the boot logo separately.

To add a tool, give it a page ID in `src/wb.h`, a title and an entry in
the `tools` catalogue in `src/launcher.c`. Snapshot pages can use
`wb_inspect` in `src/inspect.c`. Streaming pages should bound reads per
tick and release their descriptors when the user leaves.
