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

**Games** leaves Workbench and runs the existing Instant Play and frontend
sequence. **Settings** lets you make Games the default. Hold Start or keep
a finger on the screen through the end of boot to enter Workbench once.
The setting lives in `/mnt/FunKey/workbench/games-first`. If fb0 is
incompatible, no suitable input is available, or the last input disappears,
boot continues to the existing launcher. Menu or Esc also exits.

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
