# T113 G1392 framebuffer handoff

## Build the boot package and both kernels

The `mipi_640x480` branch uses the 1080 × 1240 panel. Recovery packages
U-Boot and the shared Linux DTB in `boot_package.fex`. FunKey and Recovery
have separate Linux patch directories. A root filesystem update alone
leaves the old boot package on the card.

Use a Linux build host with the project's Tina source archives. From the
project root, run `make sdk image` for a fresh build. For an existing
build with the SDK already installed, regenerate the patched build trees
first. The following commands discard changes inside those three generated
package directories.

```sh
make Recovery/uboot-dirclean
make Recovery/linux-dirclean
make FunKey/linux-dirclean
make image
```

Use `images/FunKey-sdcard-T113.img` on a test card. Keep a working card
available for comparison.

## Verify the handoff

Capture UART0 at 115200 baud from power-on. Check the final U-Boot messages
before Linux starts. The display properties may be written more than once
as U-Boot switches to the Linux DTB.

| Stage | Expected evidence |
| --- | --- |
| U-Boot | `DISP2: boot_disp=0x00000104` and `DISP2: boot_fb0=` with a nonzero address |
| Linux probe | `smooth display screen:0 type:1 mode:4` and `lcd0 keeping G1392 reset high` |
| Copy | `DISP2: copied boot_fb0` |
| Display engine | Two consecutive display interrupts observe Linux's framebuffer on the UI layer before the kernel frees the logo buffer |

Check the device tree Linux actually received from the target shell.

```sh
disp=/sys/firmware/devicetree/base/soc@3000000/disp@5000000
xxd -p "$disp/boot_disp"
tr -d '\000' < "$disp/boot_fb0"
echo
cat /sys/class/graphics/fb0/bits_per_pixel
```

Expect `00000104` and 16 bits per pixel. The first five fields of
`boot_fb0` are hexadecimal address, width, height, bits per pixel and
stride in bytes. A tightly packed RGB565 buffer has
`<address>,438,4d8,10,870`. Linux copies the logo into its own framebuffer,
so the physical addresses can differ.

## Failure checks

- If U-Boot reports a failed handoff, check its first error and confirm
  Linux runs the full panel power-on sequence. On this path PB6 should
  pulse high, low, high. During a smooth takeover PB6 should stay high.
- If the kernel logs `scanout unconfirmed` or `unsafe boot_fb0 range`, it
  keeps the original pages reserved. Check the layer address and display
  interrupts before changing the timeout.
- For displacement already visible in U-Boot, inspect the DSI video start
  register with `md.l 05450014 1` after the logo appears. Bits 16 through
  4 should equal 1265, calculated as 1240 active lines + 24 lines of
  back porch including sync + 1. Verify the logo position through Linux
  startup and check the first userspace frame and suspend/resume.
