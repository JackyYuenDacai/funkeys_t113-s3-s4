"""Run the ARM test build through Pop Star using an isolated save."""
import argparse
import array
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check import read_rom, verified, ROM_HASH

PAD = ("300:s,308:,470:s,478:,615:s,623:,710:s,718:,800:l,820:,840:a,850:,"
       "940:s,950:,1010:l,1024:,1060:a,1070:,1200:s,1210:,1330:s,1340:,"
       "1450:a,1460:,1540:a,1550:,1600:r,1780:rb,1910:d,1930:r,1950:ra,1965:r,"
       "2070:rb,2240:d,2260:r,2390:rb,2490:d,2510:r,2650:ra,2670:r,2785:")


def check(binary, rom, work):
    verified(work / "cart.z64", read_rom(rom), ROM_HASH)
    args = ["qemu-arm-static", "-cpu", "cortex-a7", "-L", "/usr/arm-linux-gnueabihf",
            binary.resolve()]
    env = {k: v for k, v in os.environ.items() if not k.startswith("DRM_")}
    env.update(DRM_ROM=str(work / "cart.z64"), DRM_DATA=str(work), DRM_SAVE_DIR=str(work),
               DRM_NOPACE="1", DRM_EXIT_AT="3150", DRM_PADSCRIPT=PAD, DRM_WAV="sound.wav",
               DRM_CPUDRAW="0", DRM_2DBILIN="0", DRM_DUMP=str(work), DRM_DUMP_EVERY="60", KIRBY_TRACE="1")

    def run():
        return subprocess.run(args, cwd=work, env=env, check=True, timeout=125,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout

    log = run()
    frames = sorted(work.glob("f*_v002*.ppm"))
    if b"overlay 9 loaded" not in log or b"EXIT_AT 3150" not in log or len(frames) < 3:
        raise RuntimeError("Did not reach the level")
    images = [p.read_bytes().split(b"\n", 3)[-1] for p in frames]
    if len(set(images)) < 3 or any(len(set(im)) < 48 for im in images):
        raise RuntimeError("Blank or static gameplay")
    # Count green pixels inside the left card, excluding the centre divider.
    def card(image):
        pixels = [image[i:i+3] for y in range(189, 222) for x in range(228, 250)
                  for i in [3*(320*y+x)]]
        return sum(g > r+50 and g > b+50 for r, g, b in pixels)
    if not any(card(im) > 100 for im in images) or not any(card(im) < 10 for im in images):
        raise RuntimeError("Ability card did not update")
    # The fixed input sequence stops near a platform in Pop Star. Sample
    # its red enemy and the green hills without shipping a reference image.
    scene = next((img for frame, img in zip(frames, images)
                  if frame.name.startswith("f001500_")), None)
    if scene is None or len(scene) != 320*240*3:
        raise RuntimeError("Missing native 320x240 gameplay frame")

    def red_pixels(x0, x1, y0, y1):
        return sum(scene[i]>190 and scene[i+1]<120 and scene[i+2]<95
                   for y in range(y0, y1) for x in range(x0, x1)
                   for i in [3*(320*y+x)])

    if red_pixels(170, 240, 45, 85) < 100:
        raise RuntimeError("Missing fire enemy sprite")
    if red_pixels(20, 300, 28, 44) > 200:
        raise RuntimeError("Wrong background palette")
    with wave.open(str(work / "sound.wav")) as audio:
        audio.setpos(audio.getframerate()*11)
        samples = array.array('h', audio.readframes(audio.getframerate()*3))
        if not samples or max(map(abs, samples)) < 100 or sum(
                abs(x)>31000 for x in samples) > len(samples)//1000:
            raise RuntimeError("Silent or distorted audio")
    eeprom = work / "eeprom.bin"
    contents = eeprom.read_bytes()
    if len(contents) != 2048 or len(set(contents)) < 3:
        raise RuntimeError("Invalid EEPROM")
    env.update(DRM_EXIT_AT="550", DRM_PADSCRIPT="300:s,308:,470:s,478:")
    # The game rewrites its two header blocks on boot. Check the slot data.
    if b"EXIT_AT 550" not in run() or eeprom.read_bytes()[16:] != contents[16:]:
        raise RuntimeError("Save changed on title-screen reload")
    print("ARM gameplay, sound and EEPROM smoke test passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("rom", type=Path)
    opts = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="kirby-test-") as directory:
        check(opts.binary, opts.rom, Path(directory))
