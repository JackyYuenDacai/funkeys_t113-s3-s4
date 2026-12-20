# T113Boy power-off measurements and STM32L053 update

This companion to the Linux PMHID package targets the 16 MHz STM32L053C8
controller. The base project is T113Boy/Software/STM32-Firmware/l053-test
with the persistent SW1 wake fix. Its original GCC binary has SHA-256
`2a4c42889a8edb78d0128cde15f54b33561ad8f436512a878b5f75c08de8d71f`.
The MCU is programmed separately from the Linux SD image.

Run from this repository with GNU Arm Embedded GCC, newlib, patch, Python 3
and a host C compiler. Use a new output directory. The script applies the
changes to a copy, runs the host tests, builds the image, and verifies the
vectors and HEX contents. It never flashes the board.

```sh
firmware/stm32l053/build.sh /path/to/l053-test /tmp/t113-low-power-build
```

With GCC 10.3.1 the verified T113Boy-L053.bin has SHA-256
`e4ca87fadd7ecc7ff65403d45f739c895d98dbadf236d262b6d22825350d139a`.
The linked firmware keeps the existing STOP regulator, PC13 release and
press qualification, EEPROM shutdown lock, low-battery cutoff and restart
timings. Unused GPIO inputs switch to analog without pulls on the terminal
shutdown path. The RAM-only test watchdog, timer and automatic restart are
absent from this image.

## Shutdown and diagnostics

Linux checks for protocol 0xb1 at register 0x03 on probe. On supported
firmware it checks the command echoed at 0x0e after the I2C STOP callback.
It makes up to three attempts and accepts shutdown precedence over a
competing restart. Legacy devices retry failed bus writes only. The
acknowledgment means the request was queued. A voltage measurement is
required to confirm the physical rail outputs.

After a normal shutdown, wake with SW1 and run `off-report.sh` as root on
the handheld before another reset. The script uses the installed i2cget
on bus 0 to read the diagnostic bytes at 0x67. It reads no controller
battery data. It can also run over SSH without copying the script.

```sh
ssh -p 2222 root@HANDHELD sh -s < firmware/stm32l053/off-report.sh
```

* Register 0x02 bit 0 means a shutdown lock existed on boot. Bit 1 means
  a qualified SW1 wake, bit 2 indicates the 5 V recovery path, bit 3 marks
  a valid first sample, and bit 7 indicates an EEPROM error.
* Little-endian words at 0x04, 0x06, 0x08, 0x0a and 0x0c hold pre-shutdown
  capacity in mAh (65535 if unknown), wake capacity, signed current in mA,
  voltage in mV and state of charge in percent. The first valid gauge
  sample is captured before the firmware turns the processor rails on.
  This sample can include transitions and gauge filtering.
* The existing last EEPROM word at 0x080807fc stores the shutdown marker
  and previous remaining capacity in one write. Zero still permits boot.
  Any nonzero value locks boot. Legacy markers still work.
* For a battery-only comparison, record elapsed time with all cables
  removed. Divide the reported mAh difference by hours for an estimate.
  The gauge may revise remaining capacity after a load change. Check
  repeated observations against an external battery current measurement.

## Bench observations on 20 December 2026

USB-C power was absent during the current tests. UART and SWD were
connected. A temporary SRAM program sampled the BQ27441 before and after
switching rails. Negative gauge readings indicate discharge. The two
timed STOP values below are individual readings immediately after timer
wake. SysTick was suspended in STOP. The final firmware also parks the
gauge pins, which the diagnostic kept available for sampling.

| Condition | Battery discharge |
| --- | ---: |
| Linux halted with all regulators enabled | 379–380 mA |
| Four processor enables low, 5 V enabled, MCU awake | 59 mA |
| All five enables low, MCU awake | 23 mA |
| Timed STOP, original pin configuration | 19 mA |
| Timed STOP, idle inputs in analog mode | 18 mA |

A separate trial combining a second STOP with the ultra-low-power
reference setting needed the diagnostic watchdog. That option was
excluded. The small difference between STOP readings needs replication.
A 30-point loss in 2–3 hours at 2416 mAh implies about 242–362 mA if the
gauge is accurate. That loss was not reproduced in STOP. A failed
shutdown, a subsequent wake or a gauge correction remain possible.

The T113Boy.PcbDoc net list connects U1 pin 9 to the switched TP-3.3V
net and pins 24, 36 and 48 to V3-STM32. The STM32 analog rail supplies
reset circuitry. ST allows at most 300 mV between VDD and VDDA in
operation. Check both with a scope at shutdown. A board revision should
isolate VDDA from the switched net and supply it from the MCU rail with
appropriate decoupling. Do not bridge those nets. See the
[STM32L053 datasheet](https://www.st.com/resource/en/datasheet/stm32l053c8.pdf).

If cutting power resets the controller, the existing boot fallback holds
processor enables low and leaves 5 V available for SW1 recovery. This
avoids the known reset loop. In that condition the board powers the
CAN transceiver and U5 has power saving disabled through R24. See the
[TPS63020 datasheet](https://www.ti.com/lit/ds/symlink/tps63020.pdf).

The raw samples are in [power.csv](power.csv). Stage 1 is halted Linux,
stage 2 has 5 V only, stage 3 has all five enables low with the MCU
running, and stage 11 is the first sample after timed STOP. Values
include transitions. The final production restart acknowledged 0x12 and
returned to Startup. The subsequent 0x11 shutdown was acknowledged. SWD
showed all five enables low and a 1711 mAh marker. No new boot banner
appeared during the 100-second capture.

## Overnight wake on 20 December 2026

Shutdown was at about 02:11:41 Hong Kong time. A debugger connection
at the 30-minute mark failed in STOP, so there is no half-hour sample.
STM32 uptime places the SW1 wake at about 11:41:32. Flags 0x0b show
a qualified key wake and a valid snapshot, with no 5 V fallback.
Three direct RAM reads and the UART report agreed.

| Reading | Value |
| --- | ---: |
| Off interval | 9 h 29 min 51 s |
| Shutdown | 71%, 1711 mAh |
| Wake before processor power-up | 60%, 1373 mAh, 3877 mV, −20 mA |
| Estimated capacity change | 338 mAh |
| Apparent average discharge from capacity change | 35.6 mA |

The −20 mA reading is one gauge sample at wake. The 35.6 mA estimate
uses two capacity estimates. The reported full capacity also moved from
2416 mAh during the evening tests to 2315 mAh after boot. Neither number
is a continuous measurement. The UART and SWD adapters were present at
both ends of the interval. This run does not establish unplugged drain.

## Rail capture and unplugged wake on 20 December 2026

The [24 raw samples](rail-test.csv) come from a temporary SRAM diagnostic
after PMHID confirmed the STM32 accepted shutdown. USB-C was absent. UART and
SWD remained attached. The test reproduced the production GPIO sequence,
kept the STM32, ADC and gauge interface awake, and performed a software
reset at the end. The initial boot banner returned after about 12 seconds.
Startup and PMHID were verified over UART. No diagnostic was flashed.

| Time relative to processor enable drop | Stage | Observation |
| --- | --- | --- |
| −3024 to −1008 ms | 1 | VDDA estimate 3.31 V, battery discharge 392–393 mA |
| 0 to 15 ms | 2 | PA8 and PB13–15 low, PA9 high. Estimate fell to 1.90 V |
| 25 ms | 3 | PA9 low, estimate about 1.90 V |
| 30 ms onward | 3–4 | ADC saturated at 4095, voltage unknown |
| 1776 to 6066 ms | 4 | All five enables low, six samples at 26 mA, about 100 mW |

Each ADC entry averages 16 conversions of VREFINT after discarding the
first. The estimate in mV is 3000 × factory calibration / mean ADC count.
The calibration word was 1672. The first transition spans a wide range
of counts. Treat all falling-rail estimates as indicative since the ADC
itself depends on VDDA. Saturated entries have blank voltage estimates.
Blank gauge entries mean no gauge sample was requested. The ODR and IDR
columns hold GPIOB in bits 31–16 and GPIOA in bits 15–0. They establish
the logic levels at the enable pins only. No independent VDD measurement
was available. A disconnected ST-LINK voltage-sense lead can make its
reported voltage unrelated to the board.

In a separate test the user removed USB-C, UART and SWD, chose Power off,
observed the board stay off and woke it with SW1. UART was reconnected
after boot. Protocol 0xb1 reported flags 0x0b, 1290 mAh at shutdown and
at wake, 56%, 3833 mV, and −21 mA at the first valid sample. This excludes
the firmware's 5 V recovery path on that cycle. The 5 V enable is released
at MCU startup before the first gauge read. Gauge averaging and the wake
transition limit the accuracy of that sample as a measure of STOP current.
An unchanged integer mAh reading over a short interval is inconclusive.

## Hardware checks in priority order

1. Verify the fitted REG-IC1 and RP2 and measure V3-STM32 at CP1 pad 2
   against ground. The PP-REG schematic, PCB component data and PDF BOM
   specify TPS62840DLCR with 4.7 kΩ from VSET pin 5 to ground. The builder
   confirmed a 100 kΩ resistor was fitted instead. For the TPS62840 this
   falls in the 97.92–106.08 kΩ range selecting 3.2 V (102 kΩ nominal).
   At 3.2 V the initial difference from the 3.31 V analog supply is about
   0.11 V. By 15 ms it would be about 1.3 V if VDD stays regulated. Changing
   RP2 alone cannot keep VDDA powered through shutdown. See
   [TI TPS62840, Table 1](https://www.ti.com/lit/ds/symlink/tps62840.pdf).
2. Capture V3-STM32 and TP-3.3V together during shutdown and wake. U1
   pin 9 uses TP-3.3V (PCB net OLED_EN), shared with the processor, Wi-Fi
   and storage. The measurements show the analog supply falling while
   the controller continues executing. After confirming the regulator
   voltage, revise the PCB to supply isolated pin 9 from V3-STM32 with
   100 nF and 1 µF local decoupling to VSSA. Keep the processor supply
   switched. U1 pin 1 is unconnected in this layout. Check the unused
   VLCD connection for the fitted L053 against
   [ST AN4467, section 1](https://www.st.com/resource/en/application_note/an4467-getting-started-with-stm32l0xx-hardware-development-stmicroelectronics.pdf).
3. Check 5 V at C14 pad 1 and the audio rail at C106 pad 2. U13 takes
   VBAT-OUT directly. Its enable at R92 pad 1 has a 100 kΩ pull-up to
   the switched supply. If it remains high, investigate the audio load.
   TI specifies EN low at or below 0.4 V and high at or above 1.2 V for
   the [TPS63001](https://www.ti.com/lit/ds/symlink/tps63001.pdf).
   The joystick supply on the left wing is also always connected.
4. Compare battery current with all external leads removed before and
   after any board change. Repeat shutdown, SW1 wake and restart. This
   trace alone cannot identify the component drawing the remaining
   current or establish the cause of the reported 30-point loss.
