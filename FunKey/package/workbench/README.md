# t113boy-startup

The T113 startup screen runs after assembly tests.
It uses the bundled LVGL 8 sources, Linux evdev and a 1080 × 1240
RGB565 canvas in RAM (2.55 MiB). Startup presents a finished frame by
switching framebuffer pages. Each hidden page receives both the current
changes and any updates it missed on the previous frame. Startup restores
page zero before launching games, even after a failed flip. If a retry
still cannot verify page zero, the session restarts Startup and leaves
the game unopened. Single-page devices and the in-game
overlay copy the finished changes to the visible page. The LVGL pool
reserves 128 KiB. Other memory includes the capture buffers, log rows,
program code and stack. Animated themes additionally cache an RGB565 scene
and a coverage mask, about 3.8 MiB at full resolution.

During wallpaper animation the launcher restores the old and new particle
positions from the cached scene in 32 × 16 pixel blocks. Navigation draws
the new view before the next animation step. Wallpaper updates drop to at
most 5 Hz after 10 seconds without input. The next input restores the
theme's frame rate. This is separate from the user’s auto-sleep setting.

The Linux host test `launcher_pages` checks the visible page against the
RAM canvas after each update, including partial changes and padded rows.
The `themes` test compares incremental animation with full redraws for
all five bundled packs when the host theme libraries are available.

![T113Boy boot logo](examples/t113boy-boot.png)

The boot logo and loading screen share the pixel artwork in
[`brand.h`](src/brand.h). Run `sh FunKey/package/workbench/tools/boot-logo.sh`
to regenerate both T113 boot resources after editing it. The generator
checks the resource layout and replaces only the 480 × 320 RGB565 pixels.

Startup shows the selected game, emulator and launch action while the
emulator opens. Its SDL 1.2 framebuffer driver keeps this image through
the first native single-buffer video setup. An emulator that switches
display modes or draws its own black frame can still interrupt the image.

![Game loading in Wave, Arcade and Pocket](examples/loading.jpg)

## Getting around

Home has four tiles for **Games**, **Utilities**, **Toolbox** and **Settings**.
The **Recently played** card shows the latest title and opens the history.
B from that history returns directly to Home.

Use the D-pad to move, A to select and B to go back. Start opens Toolbox
from the home screen. On a touchscreen, tap a tile or use the arrow, A
and B buttons at the bottom of a tool. Tap the color bars to exit.

Bluetooth and USB gamepads can connect while Startup is running. On
a DualShock 4, use the D-pad or left stick to move, Cross to select,
Circle to go back, Options for Start and PS for the System Menu.
For a DS4, open **Settings → Bluetooth**, turn Bluetooth on and press
**Start**. Hold **Share + PS** until the light bar flashes. Choose **Refresh**
to check the result. See [DualShock 4 setup](DS4.md) for USB, automatic
reconnection, game controls and the T113Boy DIY controller.

Tap **Power** at the bottom of Home, or open **Settings → Power** or
**System Menu → Power** in Startup. **Screen sleep** paints the OLED black
and pauses launcher refreshes. Both manual and idle sleep turn off Wi-Fi
and Bluetooth. Linux keeps running. Tap the screen or press an onboard
button to wake. A short press of the onboard Power button also wakes
Startup without selecting an action. A disconnected Bluetooth controller
cannot wake Startup.
The display and controls resume without waiting for the radios. Startup
restores only radios that were on, in parallel, and immediately retries
eligible Bluetooth auto-connect devices. Some controllers require a press
of their own power button. Manual sleep interrupts Wi-Fi sessions.

**Restart** and **Power off** default
to Cancel. Eject shared storage on the PC and stop sharing before confirming.
Linux syncs and shuts down through STM32 PMHID. The in-game overlay keeps
its existing controls so you can save and return to Startup first.

In **Settings → Power**, tap **Idle auto sleep** or select it and press A.
Each press cycles through Off (default), 30 seconds, 1, 2, 5, 10 and
30 minutes. The timer blanks the screen while Startup is idle. A tap or
button press wakes the previous page without activating a control.
Games, browser sessions, music playback, connection screens, busy file
tools and active CAN or serial captures are exempt. This includes a quiet
bus waiting for a trigger. Pausing or disconnecting the monitor lets the
idle timer run again. An established Wi-Fi SSH session on port 2222 also
postpones idle sleep. A listening SSH server alone does not.

The console login starts `t113boy-session` under `setsid` with standard
streams redirected to `/dev/null`. Startup and its games leave the serial
shell available. A session lock prevents duplicate launches. Startup
retries after a display or input failure and ignores old boot preferences.
Q opens the System Menu and Esc goes back.

**Games** opens the ROM library. Pick **Browse ROMs**, **Recently played**,
**Favorites** or **Emulators**. **Resume Instant Play** appears only if a
saved session is pending. After it ends, the boot session runs Startup again.

## Appearance

Open **Settings → Appearance** to select a theme, preview wallpapers,
export a pack or reload changes. **Motion** controls the animated
backgrounds in Wave, Arcade, Pocket, Aurora and Matrix. The active theme follows you through submenus and the in-game System Menu. See [theme packages](THEMES.md) for editing, loading
and caching portable designs.

![Wave, Arcade and Pocket on Home and Power](examples/themes.jpg)

[Matrix](examples/Matrix.t113theme) includes OCR-A lettering, custom icons and programmable digital rain.

![Matrix on Home, Settings and Power](examples/matrix.jpg)

## Handheld controls

The header shows volume by the speaker and handheld charge by the battery.
The gamepad icon shows the lowest reported controller charge when available.
Both refresh every five seconds. Only handheld charge triggers save reminders.
The gauge reads T113Boy PMHID or its unbound STM32 on I²C bus 0, then
falls back to an identified system battery. Missing readings show dashes.
The original `funkey-workbench` path remains available for boot scripts.

Open **Settings** to manage connections, controls, appearance and power.

![PC simulator showing Utilities, Settings, Gestures, Power and file sharing](examples/controls.jpg)

- **Wi-Fi** shows the connection and IP address. Scan, select a network,
  and choose Join or Enter password. The keyboard cycles through lowercase,
  uppercase and symbols using the bottom-left key. Password entry is masked.
  New networks support open and WPA/WPA2 Personal with 8–63 printable ASCII
  characters. Successful connections save through wpa_supplicant. Select
  a saved network to reconnect, disconnect or forget it.
- **Bluetooth** controls the adapter and scans using BlueZ. Put the peripheral
  in pairing mode, choose **Scan**, select it and choose **Pair and trust**.
  When BlueZ requests a code or confirmation, check the name and address
  on the prompt before continuing.
  - For a PIN, enter the device's code including any leading zeros. Use
    **ABC** for letters and **123** to return to digits. PINs can have
    1–16 letters or digits. A passkey accepts 1–6 digits.
  - Tap the keypad or use the D-pad and A. Choose **Del** to correct
    a digit, **Pair** or Start to submit, or B to cancel. Startup shows
    the character count and does not save the entered code.
  - If both screens show a number, choose **Codes match** only when the
    numbers agree. If prompted to type on a Bluetooth keyboard, enter the
    displayed code on that keyboard and press Enter.
  - BlueZ saves successful bonds. Choose **Connect** to reconnect or
    **Forget** to remove the bond. Startup restores the previous pairing
    mode after each attempt.
  - Startup trusts a newly paired device automatically so it can request
    connections without prompting. Scanning and reconnecting leave trust
    unchanged. Choose **Remove trust** or **Trust device** on a saved device
    to change this permission.
    Paired, trusted DS4 controllers default to **Auto reconnect** in Startup
    and games. Other devices can opt in to retries every 30 seconds while
    Startup is outside connection settings. Blocked devices are skipped.
  - **Disconnect** pauses automatic retries until you choose **Connect**,
    cycle the adapter or reboot. Removing trust or forgetting the
    device clears its reconnect preference. Preferences live in
    `/etc/bluetooth/t113boy-reconnect.conf`.
  - **Peripheral battery** checks BlueZ Battery1 and the Linux controller
    battery with the same Bluetooth address. A dash
    means the connected device has no available reading. Zero is shown as 0%.
- **USB & FTP** shares the SD data partition, one method at a time.
  - For USB, connect a data cable and select **Share SD over USB**.
    Finish transfers and eject the disk on the PC before choosing
    **Reclaim storage**. Wait for local SD capacity to reappear.
  - For Wi-Fi, select **Start FTP over Wi-Fi**. Keep the page open and
    connect from the same subnet with a passive FTP client on port 2121.
    Use the displayed address, user `t113boy` and temporary password.
    Anyone with those details can read, replace and delete SD data.
    FTP sends files and passwords in clear text. Use trusted Wi-Fi only.
    Finish transfers and select **Stop FTP**. Idle clients disconnect
    after three minutes and the server stops after ten minutes without clients.
- **SSH remote** starts a key-only Wi-Fi listener on port 2222. It starts
  off after each boot. **Stop Wi-Fi SSH** blocks new logins and leaves
  existing shells open. USB SSH operates separately. See [SSH setup](#ssh-setup).
- **Gestures** covers two- and three-finger swipes in four directions,
  taps and holds, plus two-finger pinches. Use **Next** and **Previous**
  to browse the three pages. Tap a row or use Left and Right to change it.
  Lift all fingers within 1.8 seconds. Hold still for at least 0.65 seconds
  for a hold. Existing assignments carry over and new gestures start off.
  By default, three-finger swipes up and down toggle the System Menu.
  Pinching in lowers volume and pinching out raises it.
  - Choose Off, System Menu, Volume up/down, Brighter, Dimmer,
    Mute / unmute, Max or Min brightness, Screenshot, To Startup,
    Power menu or Settings. Screenshots go to `/mnt/Gallery/` as PNG files.
  - In supported games **To Startup** opens the exit confirmation.
    Power and Settings open the System Menu during play.
- **Sound effects** offers Off, Tick, Pop and Chime separately for
  navigation and opening. Tap a preview to replay it. Effects start at
  60% and follow master volume. Setting the effects level to zero mutes
  both without changing game audio.
- **Battery dashboard** shows charge, voltage, signed current and power,
  health and remaining and full capacity. Tap the battery in Home or
  Utilities for a shortcut. Values refresh every five seconds or with A.
  The STM32 display assumes mV, mA, mW and mAh for its raw gauge words.
  Confirm these scales on your board before relying on absolute readings.
- **Controller manager** lets you select a pad and use Left or Right to
  remap Confirm, Back, Start and System Menu. Assigning an occupied button
  swaps the two bindings. The onboard Menu button opens the System Menu.
  The D-pad stays fixed. The editor always accepts the default buttons.
  **Calibrate stick** records the released center, left, right, up, down
  and a final released center. Press A at each position. A board without
  usable stick data cannot complete calibration. Choose **Save and apply**
  to keep changes, or B to discard. **Restore defaults** also requires Save.
  Up to 12 profiles are stored in `/mnt/FunKey/workbench/controllers-v1`.
  Identical pads without distinct device IDs may share a profile. Mappings
  apply to Startup and its overlay. Emulators retain their own controls.

### SSH setup

The handheld accepts a single OpenSSH Ed25519 public key from the shared
SD drive. Approval grants root access. Each PC should have its own key.
Keep the private key on the PC.

1. On a new PC, run `ssh-keygen -t ed25519 -f ~/.ssh/t113boy`. If a key
   already exists, keep it. Use `ssh-keygen -lf ~/.ssh/t113boy.pub` to
   display the public key fingerprint.
2. In **Settings → USB & FTP**, select **Share SD over USB**. Copy only
   `t113boy.pub` to the top level of the shared drive beside `Gallery/`.
   Eject the drive on the PC and select **Reclaim storage**.
3. Go to **Settings → SSH remote → Import public key**. Compare the full
   SHA256 fingerprint with the PC. Select **Authorize this key** only
   when they match. Cancel is selected initially. Copying a file alone
   never authorizes a key. This step leaves existing keys in place and
   creates a private host key on a fresh image.
4. Select **Start Wi-Fi SSH** and run
   `ssh -i ~/.ssh/t113boy -p 2222 root@ADDRESS` using the displayed address.
   On first connection, verify the handheld's host fingerprint separately.
   A trusted serial console can show it with
   `dropbearkey -y -f /root/.ssh/t113boy_host_ed25519`.

Authorization persists in `/root/.ssh/authorized_keys` after the file on
the shared drive is removed. To revoke access, remove the corresponding
line from that file on the root filesystem using a trusted console.

![SSH settings, fingerprint review and the Games library in the simulator](examples/ssh.jpg)

### Low battery during play

While discharging, the header warns at 15% or below. For recognized games
the gesture service requests the supervised System Menu once at 15% and
again at 8%. Save in the emulator and connect power. The reminder itself
does not write a game save. Charging or recovery above the warning thresholds
rearms reminders. Missing gauge data suppresses alerts. The STM32 driver's
existing shutdown policy still applies.

The **System Menu** in T113Boy offers Resume, volume and picture brightness
controls, Settings and Home. B resumes the previous screen. Brightness
adjusts the display processor within 20–80 for this session. It does
not change OLED panel power.

During a game the gesture opens the **T113Boy System Menu** on the
1080 × 1240 RGB565 framebuffer. Choose **Resume**, tap B, or repeat
the gesture to return. A three-minute limit automatically resumes the
game if the menu is left open. Sound effects are suppressed while the
game owns the audio device. A brief audio gap can occur on resume.

Press **Menu** on the handheld, **PS** on the DS4 or use the system gesture
to open the T113Boy panel in a game. In DraStic tap and release **Menu**.
The old **Menu + Start** and **Menu + Select** shortcuts open this panel too.
Use **Resume** to play or adjust the volume and brightness without leaving
the game. At 0% both digital audio channels are muted. The hardware
playback clock stays active so games can start and stop normally.

1. Press Down twice from **Resume**, then Left or Right to choose a slot
   from 1 to 9. You can also tap a numbered slot.
2. Choose **Save state** or **Load state**. Loading requires an occupied
   slot. Confirm before replacing a save, loading a state or restarting.
   The panel hides unavailable commands. Each emulator uses its own save
   format, so choose the same emulator again to load a state.
3. Choose **Return to startup** and confirm to go back to the home tiles.
   A standalone PicoArch session offers **Exit game** instead. **Cancel**
   is selected initially. Press B to cancel a confirmation.

The gesture service checks the active PID recorded by the game launcher.
A supervisor pauses the recognized process, saves the visible pixels
and restores them before resuming the process, including on a menu crash.
A missing PID, an exclusive touch grab or a different video mode can
prevent the menu from opening. The panel has no link to an older in-game menu.

| Program | State handling | Restart |
| --- | --- | --- |
| PicoArch | Nine slots when supported by the core | Yes |
| gpSP, GnuBoy, FCEUX, PocketSNES, PCSX ReARMed, PicoDrive and Mednafen | Native slots 0–8 appear as 1–9. Existing quick saves resume automatically. | Yes |
| DraStic | Native `.dss` files 0–8. Layout and quick-save shortcuts still work. | No |
| Miyoo64 and optional SDLRetro | Use the game's own saves before exiting. | No |

The panel covers game controls. Emulator-specific options such as PCSX
disc swapping are unavailable here. GMenu2X and RetroFE keep their frontend
navigation. The system gesture offers quick controls while either is active.

For an existing Buildroot tree, clean and rebuild Workbench, the standalone
emulator packages, steward-nds and miyoo64 together. The seven rebuilt SDL
emulators install markers in `/usr/share/t113boy/menus/`. Only a marked game
on the active graphics terminal receives its menu key through the controller
bridge. Older installations get the common panel with Resume, volume,
brightness and exit. Never copy a marker without its matching binary.

The legacy `keymap` helper skips its GPIO mapping commands when
`fkgpiod` is absent. Waiting on an unread FIFO there previously blocked
PicoArch before it could draw its menu.

The service `/etc/init.d/S51gestures` monitors the LGE multitouch device
without grabbing it. Apps still receive their original touches. Gesture
and sound assignments save automatically to
`/mnt/FunKey/workbench/controls-v1`. Gesture actions pause while the
SD data partition is shared over USB. The PC simulator keeps settings
in memory and does not access audio or input hardware.

Open **Utilities** for the following tools. The shared drive contains
`Music/`, `Gallery/`, `Theme/` and `Wallpapers/`. After copying files,
stop FTP or eject and reclaim USB storage before opening these tools.
Music and Gallery search their own folders, including subdirectories,
up to 16 levels and 4096 entries. Reopen either tool to refresh it.

| Tool | Use |
| --- | --- |
| [Web browser](#web-browser) | Select the full-width tile at the top to browse and search with NetSurf. |
| Save manager | Create verified snapshots, browse saved files and restore a selected file with an Undo copy. |
| Files | Browse SD folders and check file sizes without modifying files. |
| ROM scan | Count matching files across the 16 systems. A multi-track game can contribute several files. |
| Storage | Check free space and open the USB and FTP sharing controls. |
| Gallery | Open JPEG and PNG files in Gallery/ with the entire image fitted to the screen. |
| Play timer | View the last game duration and total game time in this launcher session. |
| Music | Play MP3 and WAV files in Music/ in filename order. Use up/down to browse and A to play or pause. Left/right skips tracks. B stops playback and returns to Utilities. |

Tap a track to play it. The center button pauses or resumes the playing track
even while browsing. Playback advances to the next file until the list ends.
The player uses mpg123 and aplay with the default ALSA device.

### Web browser

Connect to Wi-Fi and choose **Utilities → Web browser**. Startup hands
the display to `/usr/bin/t113-browser`. The home page is local. Tap the
address bar, enter a URL or search terms, then tap **Go** or **Enter**.
Bare domains use HTTPS. Searches go to DuckDuckGo.

- Tap a link to follow it. Swipe to scroll. With the controller, move the
  pointer with the D-pad, press A to click and use L/R to scroll.
- With no physical keyboard, tapping the address bar or an editable text,
  password or multiline field opens the touch keyboard. Tap **Hide**, press
  B or tap outside to dismiss it. Plugging in a keyboard hides it. After
  unplugging, tap an editable field again to bring it back.
- Press **Start** or tap **Exit** to return to Utilities. Browsing time
  does not count towards game time.

NetSurf starts with basic JavaScript enabled through Duktape. For pages
that stall on scripts, tap **JS on** to switch to **JS off**, then tap
**Reload**. The switch applies to subsequent page loads. Scripts have a
two-second execution limit. Modern web apps and some verification pages
may require features that NetSurf lacks. Cookies last until you exit.

The browser uses Droid Sans Fallback for Chinese characters missing from
the page font. It displays Traditional and Simplified Chinese. The touch
keyboard still uses a US English layout.

### Back up and restore saves

1. Close the game, open **Utilities → Save manager** and choose **Create
   verified backup**. Startup copies recognized saves and states, including
   DraStic `.dsv` and `.dss` files and the optional N64 port's
   `FunKey/.miyoo64/Kirby64/data/eeprom.bin`, into `/mnt/Save backups`.
   Other `.bin` files are excluded. Startup reads back
   the files and checks SHA-256 before publishing the snapshot. Keep the
   card inserted. Allow room for copies on the same SD card.
2. Select a Session or Undo snapshot. Startup checks the manifest and all
   listed files before showing the contents. Start repeats verification.
   Older snapshots without checksums are available for manual recovery
   only. Keep a separate copy on another disk in case the card fails.
3. Choose one file and check its SD-relative path. Cancel is selected by
   default. Select **Restore file** and press A. Startup verifies the
   snapshot again, backs up any existing destination as an Undo snapshot,
   and checks the replacement before renaming it into place.
4. To revert, open the selected Undo snapshot and restore its file.

The index allows 4,096 saves, 16 subdirectory levels and 1 MiB of combined
path names. The manager rejects unsafe paths and does not follow symlinks.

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

### PicoArch checkpoints and display

Open a title from **Recently played** or **Browse ROMs**. If the selected
core has saved states for that game, **Continue** loads its automatic
checkpoint or, if absent, its newest manual state. **Browse saves** lists
the checkpoint and individual slots. **Start new game** skips loading a
state and keeps in-game saves. Games without matching states show **Play**.

NES checkpoints preserve the game's own pause state. If **Continue**
restores a still picture, press **Start** or DS4 **Options** once. If that
works, save to a free slot. For an offline copy, see
[Recover a paused NES checkpoint](NES-RECOVERY.md).

New PicoArch checkpoints use a `rom-…` folder under the core's save
directory. Its name depends on the full ROM path, including the system,
subfolders and extension. Moving or renaming the ROM changes this folder.
Older, flat `.stN` slots remain usable when just one compatible ROM matches
the name. If multiple ROMs match or a scan is incomplete, Startup warns
you and leaves those slots untouched. PicoArch writes separate checkpoints
for each ROM. In-game SRAM and RTC file locations are unchanged.

When building from an existing Buildroot output tree, clean the PicoArch
package first so the checkpoint and menu patches apply. Rebuild both PicoArch and Startup
before installing the update.

On the T113, **Hardware scaling** is enabled by default. In **Scaled**
mode the display engine enlarges supported native game frames to fit the
panel, centering the picture and preserving its proportions. The System
Menu uses the full screen. Choose **Stretched** only if you want to fill
both axes. Unsupported formats and layouts fall back to software scaling.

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

### Metal Slug 2

With **FB Alpha 2012**, press **Start** on the handheld or **Options** on
the DS4 at the title screen. PicoArch enables the game's Free Play switch
for `mslug2` by default. This leaves the combat buttons and other games
unchanged. If a resumed game still asks for a coin, press **Select** or
**Share**, release it, then press **Start** or **Options**.

To use arcade credits on purpose, set
`fbalpha2012_dipswitch_mslug2_Free_play = Off` in
`/mnt/FunKey/.picoarch/data/fbalpha2012/mslug2.cfg` and start a fresh game.

### Nintendo DS

Put `.nds` titles in `/mnt/NDS` and open **Games → Browse ROMs →
Nintendo DS → Choose emulator → DraStic**. Config, saves and states
live under `/mnt/FunKey/drastic`. A transient working directory under
`/run` points at those files and the read-only assets.

The Buildroot package pins [JackyYuenDacai/nds at 1f156986](https://github.com/JackyYuenDacai/nds/commit/1f1569869d750dd66a8241f7718a5dcf42d64aee)
from `t113-s4`. Build with Python 3.9+, dpkg-deb and an ARMHF glibc
cross compiler. Set `STEWARD_NDS_CROSS` to override the default
`arm-linux-gnueabihf-` prefix. The package runs the T113 scaler tests,
keeps its loader and libraries under `/usr/games/drastic/hack/lib` and
links the missing ARMHF interpreter path to this loader on the musl
image. The kernel launches the unmodified core directly so the heap
stays clear of its fixed DS memory mappings.

The NDS port uses the T113 Display Engine to scale native 256 × 192
screens from alternating RGB565 framebuffer pages. The default stacked
layout uses a centered 336 × 386 source region and the single-screen
layout uses 256 × 294. Touch follows the displayed layout. The panel
stays at 1080 × 1240 and G2D framebuffer export stays disabled. Menus,
high-resolution rendering and unsupported hardware use software scaling.
Set `NDS_DE=0` to force software scaling for a comparison. Run
`/usr/games/drastic/launch.sh --check` to verify the loader and devices
without taking over the screen. The packaged port also accepts one Linux
gamepad alongside the keyboard and touchscreen. Cross, Circle, Triangle
and Square map to A, B, X and Y. Options and Share map to Start and
Select. With a working touchscreen, the panel owns the stylus. L2 alone
cannot redirect movement or A to the stylus. Menu + L2 still saves.
The game uses a private 44.1 kHz ALSA profile to request the full
8,192-frame buffer from the codec. Set `NDS_AUDIO=system` to use the shared
mixer instead. PS acts as the NDS Menu key. Use the configured touchscreen
gesture for the T113Boy System Menu during play. See
`/usr/games/drastic/t113-README.md` for the keyboard and menu shortcuts.

## Windows simulator

Open **FunKey-Workbench.exe** in a writable folder on 64-bit Windows 10
or 11. It creates a private `mock-sd` folder beside the executable only
on first use. Its 29 fictional titles and emulator entries are empty
files. PC launches show the selected ROM, program and core. The simulator
uses the same LVGL renderer and controller as the device, simulates bus
traffic and never executes the mock files. Favorites, recents and emulator
choices persist inside the mock card. Continuous recordings go to
`mock-sd/mnt/FunKey/workbench/logs`. Single debug snapshots stay in memory.

Press **Space** on Home to try the five instruments in the middle column.
**CAN dashboard** reads the included `Demo.dbc` with simulated motor speed,
temperature and voltage on ID `0x120`. **Signal plotter** reads those same
three values as serial CSV. The mock serial ports also respond to Modbus
register reads. **USB devices** shows two adapters and a controller.
Start **Data recorder**, press Space for a bookmark, then B to close the
file. Open **Logs** to preview the recording.

Try **Settings → Bluetooth → Scan** with the simulated **Legacy PIN speaker**
(`0042`) or **Passkey sensor** (`012345`). These codes work only in the
simulator. The list also includes a code comparison, a keyboard that
simulates typing the displayed code and a pairing authorization request.
Select a saved device to try trust and reconnect. The **Passkey sensor**
reports 0%, while the **Legacy PIN speaker** has no battery reading.

**Save manager** includes both valid and damaged example snapshots.
Simulated saves, profiles and serial presets stay in memory. Use
Left and Right in **Battery dashboard** to try charging, low battery and
missing readings. Arrow keys simulate stick movement during calibration.
The simulator never connects to host radios, serial adapters or CAN buses.

| Control | PC input |
| --- | --- |
| Move or page | Arrow keys or click the on-screen controls |
| Select | Enter, A or a click |
| Back | Escape, Backspace or B |
| Start | Space or S |
| System Menu | M |
| Remappable controller buttons | A, B, S, M, X, Y, L and R |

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

Press Start on Home or select **Toolbox**. Use Left and Right to move
between the three columns and Up and Down to choose a tool. Each running
instrument owns its ports. It keeps working under the System Menu and
releases them when you leave the tool. Active capture, plotting and
Modbus polling postpone idle sleep.

| Tool | Operation |
| --- | --- |
| Data recorder | Stream CAN, serial RX or both to rotating CSV files on the SD card. |
| CAN dashboard | Decode a selected DBC signal into a physical value, gauge and history. |
| Modbus RTU | Poll holding or input registers on multiple devices over one serial port. |
| USB devices | Inspect attached devices, interfaces, drivers and serial port names. |
| Signal plotter | Plot numeric serial lines, a CSV column or a decoded CAN signal. |
| CAN Debug | Read classic SocketCAN frames, inspect timestamps and standard or extended IDs, set an exact numeric ID filter, pause and save. |
| Serial Debug | Select an available port and 8N1 baud rate. Toggle ASCII and hex. Review a short hex command before sending. |
| I2C Tools | List kernel-registered buses, devices, addresses and drivers without probing the bus. |
| GPIO | Inspect line names, directions and reported owners without requesting or driving pins. AL means active low. A missing owner does not establish that a pin is safe to use. |
| Logs | Browse continuous CSV recordings and CAN or serial snapshots. The binary preview displays bytes in hex. |
| Toolbox | Includes boot framebuffer details, recent DISP2 kernel messages, system information, color bars and button testing. |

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

### Data recorder

1. Select an active CAN link, an available UART, or both. Set an unused
   input to **Off**. Set the serial baud rate (8N1) and select a segment
   size of 1, 2 (default), 8 or 32 MiB. A down CAN link can be started
   separately in **CAN Debug**. The recorder only receives data.
2. Select **Start recording**. Start or **Add bookmark** inserts a numbered
   marker. B or **Stop recording** flushes the file and returns to setup.
   Stop before sharing or removing the SD card. A disconnected port or
   storage error ends the session with a status message.
3. Open **Logs** for a bounded preview. Full CSV files live under
   `/mnt/FunKey/workbench/logs`. Each segment has a header and a name
   such as `20260601-150522-001-rec-000003.csv`. Rotation opens a new
   file and preserves previous files. The handheld checks available
   space before each segment and reserves an extra MiB for other uses.

CAN, SERIAL and MARK rows share elapsed milliseconds since Start and
Unix wall-clock seconds. Elapsed times describe when Startup drained the
input batch. CAN rows also include the frame timestamp. Serial rows carry
up to 16 raw bytes as hex, independent of message boundaries. The writer
buffers 16 KiB and flushes to the OS at least once a second during normal
polling. Rotation and Stop sync to storage. Slow media or heavy traffic
can overrun device queues. Verify throughput on the intended hardware.

### CAN dashboard and signal plotter

Copy a classic CAN `.dbc` file into `/mnt/FunKey/workbench/dbc/` on the SD
card. Create the folder if needed. Open **CAN dashboard** and select the
link, DBC file and signal. The importer reads up to 32 filenames, 1 MiB
per file, 2,048 bytes per line and 256 signals. It supports signed and
unsigned 1–64 bit integers in Intel and Motorola order, scale, offset,
limits and units. Extended identifiers use bit 31 in the DBC message ID.
Multiplexed signals, floating-point wire types and CAN FD are unsupported.

**Signal plotter** also accepts a single decimal number per serial line or
one of the first 32 comma-separated fields. Select the source, port, baud
and column, then start. For example, column two of `1500,48,12.4` plots
`48`. Send CR, LF or CRLF after each row. Rows longer than 511 bytes and
invalid numeric fields are skipped.

Both views show the latest, minimum and maximum values for up to 128
samples. Horizontal spacing represents samples. Left and Right switch
channels. A or tapping the graph pauses or resumes. While paused, new
readings are discarded. Start clears history and B returns to setup.

### Modbus RTU

Use a dedicated serial link with a single master. For RS-485 use an
adapter that controls transmit direction automatically. Opening the page
does not transmit. **Start polling** sends register read requests until
you stop or leave the page.

1. Select an available port, 1,200–230,400 baud and the framing required
   by the devices (8E1, 8O1, 8N1 or 8N2). Start rescans ports in setup.
2. Choose 1–8 devices. Use **Configure device** to select each slot, then
   set its unit address (1–247), function 03 (holding) or 04 (input),
   zero-based start offset and register count (1–125). The last offset
   must fit in 0–65535. A opens the number editor. Left/right selects a
   digit, up/down changes it, A applies and B cancels.
3. Choose **Start polling**. The instrument cycles through the slots,
   showing each first register in decimal and hex. Select a device to
   inspect all its registers. Left/right pages through values, up/down
   switches devices, and B returns to the live list. B there stops polling.

Each request checks the unit, function, length and CRC. Exceptions,
timeouts and malformed replies replace stale readings for that device.
The monitor never sends broadcasts or writes registers. Settings last
until the tool is closed.

### USB devices

Select a peripheral to see VID/PID, manufacturer, speed, interface classes,
bound drivers and associated `/dev/ttyUSB*` or `/dev/ttyACM*` nodes.
The explorer reads Linux sysfs every 1.5 seconds and on Start. It lists
up to 32 peripherals and 16 interfaces per device. Scroll details with
the arrows. It never claims an interface or opens a port.

### CAN analyzer

In the monitor press B and open **CAN activity and rates**. Each row shows
an ID, frames in the last second and the latest payload. Changed bytes
flash gold for 600 ms. The summary distinguishes standard and extended
frames and tracks the first 128 IDs. Arrow keys select or page through IDs.

Select a row to prefill the **Capture trigger** or open it directly from
the menu. Choose 11-bit or 29-bit format, enter an ID and optionally choose
a data byte, value and mask. The masked bits must match. Choose **Arm
trigger** and resume if paused. The first match freezes capture with the
matching frame included. A resumes. The trigger fires once. An active
receive filter also limits which frames reach the trigger.

**Export CAN CSV** writes the last 256 frames with local time, ID, format,
remote request flag, length and data columns. The analyzer stays passive.

### Serial terminal

- **Command presets** offers CR+LF, AT, ATI and PING plus four editable
  slots. Left or Right opens a custom slot editor. A saves the bytes
  through the cursor. Presets are stored in
  `/mnt/FunKey/workbench/serial-presets-v1`. Choosing a preset opens the
  same cancel-first confirmation as manual hex transmission.
- **Decode bytes** inspects a stable snapshot in hexadecimal, binary,
  ASCII and signed and unsigned 8-, 16- and 32-bit forms. Move the cursor
  with the arrows, press A to switch byte order, or Start to switch
  between received and transmitted data.
- **Timestamped RX / TX** shows elapsed milliseconds from opening the port.
  A freezes the view while the capture continues. Arrows scroll the
  snapshot. **Export RX / TX CSV** saves the latest 512 blocks of up to
  eight bytes each. Each block uses the time its read or write completed.
  Raw RX capture remains available independently.

Both CSV exports are under `/mnt/FunKey/workbench/logs/`. Open **Logs**
to preview them or use USB storage to copy them to a computer.

## Build and verify

The FunKey defconfig enables `BR2_PACKAGE_WORKBENCH`. For a fresh Linux
build with the project SDK prerequisites, run `make sdk image` from the
repository root. For an existing output tree, regenerate the FunKey
configuration and rebuild both the Linux kernel and root filesystem so the
new drivers and startup hook ship together. The executable installs to
`/usr/bin/funkey-workbench`.

Workbench selects the `t113-browser` Buildroot package. In a configured
FunKey output tree, run the following from the repository root to build
and check it. The browser tests use a host C compiler, Python 3 and
`qemu-arm-static`. They run the ARM browser with simulated input, a memory
display and a loopback HTTP server for JavaScript and cookie checks.

```sh
make -C FunKey/output olddefconfig
make -C FunKey/output t113-browser workbench-rebuild
sh FunKey/package/t113-browser/tests/check.sh
```

To run the isolated tests from the repository root with CMake 3.13 or newer,
use the following commands. The tests use a memory flush callback and
mocked ports. Linux also runs storage, pseudo-terminal, display parser and
SocketCAN tests. The latter skips socket filter checks if unavailable.
With GIO development files and pkg-config, Linux also tests save integrity
and Bluetooth device preferences. With dbus-daemon installed, CTest runs
the BlueZ pairing agent against a private test bus.

```sh
cmake -S FunKey/package/workbench -B /tmp/funkey-wb -DWB_HOST_TEST=ON
cmake --build /tmp/funkey-wb
(cd /tmp/funkey-wb && ctest --output-on-failure)
```

On hardware, check touch and D-pad navigation, game exits and the
return to Startup after reboot. Confirm UART0 and
UART1 are reserved, test a USB serial loopback, and compare captured CAN
frames against a known transmitter on an isolated test bus. Reopen a saved
capture in Logs. Use the [display handoff checks](../../../DISP2_HANDOFF.md)
to verify the boot logo separately.

To add a tool, give it a page ID in `src/wb.h` and an entry in
`src/toolbox.h`. Register its handlers in `src/launcher.c`. Snapshot pages can use
`wb_inspect` in `src/inspect.c`. Streaming pages should bound reads per
tick and release their descriptors when the user leaves.

### Measuring sleep with the wireless radios on and off

Use the serial console for this test. Wi-Fi drops twice. The profiler checks
for a black 1080 × 1240 RGB565 framebuffer, a running Startup, at least 15%
charge, both radios powered, Wi-Fi joined, and no active Wi-Fi SSH, FTP or
Bluetooth sessions. It changes radio power temporarily, leaving Linux and
the display mode alone. On a launcher that already turns off the radios in
sleep, start with both radios enabled before sleep. Once asleep, run
`sh /tmp/profile-sleep.sh restore` over UART to establish the on baseline.
The test finishes with both radios on. Tap to leave sleep afterwards.

Copy `tools/profile-sleep.sh` to /tmp on the handheld. For power measurement,
disconnect external power and debug supplies, keep battery power and a
non-powering serial connection, and let the gauge settle. From UART run

```sh
sh /tmp/profile-sleep.sh battery >/tmp/samples.csv 2>/tmp/events.log
```

With USB connected, use `usb` in place of `battery` for activity and wake
timing only. The gauge sits on the cell side of the power path. Positive
power measures battery charging. Neither its level nor the change in it
measures total device power with external power present.

Leave the unit untouched for about three minutes. The test discards the
first six seconds after each transition, samples every two seconds for
20 seconds and checks the radio state and display at each boundary.
An exit handler and a separate 55-second timer attempt to restore both
radios on failure. If needed, use the restore command above over UART.
After five completed windows, copy the two files to the PC and run

```sh
python3 tools/summarize-sleep.py samples.csv events.log
```

The analyzer compares each off window with the mean of its two adjacent
on windows. Interruption counts are activity indicators. The Bluetooth
time is for adapter power, not peripheral reconnection. Wi-Fi readiness
requires association and an IPv4 address. The radio toggle test does
not measure display wake latency or include wake energy in steady draw.
