# DualShock 4 on T113Boy

## Connect a controller

- **USB** — Connect a data cable to the handheld's USB host port. Leave a
  few seconds for Linux to identify the pad. The onboard controls still work.
- **Bluetooth** — Turn Bluetooth on in **Settings → Bluetooth**. Press
  **Start** on the device list, then hold **Share + PS** on the controller
  until the light bar flashes rapidly. The service looks for a single
  compatible controller for 45 seconds. Choose **Refresh** to see it.
  If two controllers are advertising, use **Scan → Pair and trust** to
  pick one. Use that same route for a device that requires a PIN.
- **After USB use** — With Bluetooth enabled, leave one DS4 plugged in for
  a few seconds. When the controller provides its Bluetooth address over
  USB, unplugging opens a 45-second window for that exact address. Put a
  new controller into pairing mode during that window. The handheld reads
  the address without changing the controller's stored host or link keys.
  Controllers without an address report need the Bluetooth shortcut.

Once paired and trusted, press **PS** to wake the pad. The service retries
after roughly 5, 15 and then 30 seconds, including while a game is running.
**Disconnect** pauses retries. Use **Connect** to resume or **Auto reconnect
→ Off** to keep them disabled across reboots. Removing trust stops retries.
The service leaves Bluetooth off when you turn it off. Use the onboard
controls to wake the handheld from screen sleep.

## Controls

| DS4 | Startup | Games |
| --- | --- | --- |
| D-pad or left stick | Move | Move |
| Cross / Circle | Select / Back | South / East face buttons |
| Square / Triangle | West / North | West / North face buttons |
| Options / Share | Start / Select | Start / Select |
| PS | System Menu | T113Boy game panel |

Startup, the overlay, PicoArch, DraStic and Miyoo64 use Linux input events.
The single-player compatibility service maps one DS4 to the original
keyboard controls for gpSP, SDL Gnuboy, FCEUX, PocketSNES, PCSX, PicoDrive
and Mednafen. It activates only while the selected game owns the active
SDL graphics terminal. The desktop shell receives no controller keystrokes.
The service also watches the built-in Menu button during these games.
Both buttons open the same panel. The optional SDLRetro launcher uses a
private SDL event adapter for its fixed Q shortcut. Its controller input
stays with SDLRetro.

## Diagnostics over SSH

```sh
/etc/init.d/S52ds4 status
t113-ds4 --pair
t113-ds4-pad --status
```

The first command shows the Bluetooth service and connected gamepads.
The second opens the same pairing window as **Start**. The third prints
the input node, transport, ID, battery and rumble support. On a supported
pad, `t113-ds4-pad --rumble` requests one 200 ms pulse. Append a Bluetooth
address to target one controller. Rumble requires the updated kernel and
an input device advertising `FF_RUMBLE`. A missing battery reading is
reported as unknown.

The Linux 5.4 image uses built-in `hid-sony`. Some DIY T113Boy controllers
report USB ID `054c:05c4` and revision `0402` but omit Sony feature report
`0x81`. If the kernel leaves this particular interface without a working
driver, `t113-ds4-wired` reads its input reports and publishes a Linux
gamepad named **Wireless Controller**. This input-only path supplies
buttons, sticks, triggers and D-pad. It leaves working HID drivers alone.
It cannot supply a missing Bluetooth address, battery telemetry or rumble.

For this DIY controller, compare two readings while moving the stick.

```sh
cat /run/t113-ds4-wired.status
sleep 3
cat /run/t113-ds4-wired.status
```

The bridge updates these counters in RAM once per second. `reports`
counts fresh interrupt packets and `changes` counts control changes
successfully written to the Linux gamepad. The frame counter advances
even at rest. If `reports` advances while `changes` stays fixed during
a physical stick movement, check the controller's own input scan.
The file exists only while the DIY fallback is active.

If the interrupt endpoint stalls or repeats the same packet, the bridge
requests the current input over the HID control endpoint. `fallback`
counts successful replies. Normal interrupt reading resumes automatically.
If both endpoints stop responding the bridge releases and rediscovers
the controller. Startup also checks for missed or replaced input devices
once per second, including during screen sleep.

If the controller is absent, check `dmesg | tail -40` for USB disconnects
or descriptor read errors. The service needs the host to enumerate the
device. Check the cable, connector and controller power if enumeration
repeatedly fails. To temporarily release the USB interface and stop DS4
retries and the legacy mapper, run `/etc/init.d/S52ds4 stop`. Use
`/etc/init.d/S52ds4 start` to resume.
