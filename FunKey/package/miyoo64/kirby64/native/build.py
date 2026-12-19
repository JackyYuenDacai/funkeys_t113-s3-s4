#!/usr/bin/env python3
"""Build an optional, private ARMv7 port in a disposable workspace."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parent
sys.path.insert(0, str(SRC.parent))
from check import HEADER_HASH, ROM_HASH, SYMS_HASH, read_rom, verified


def build(args, work):
    def run(*cmd):
        subprocess.run(cmd, cwd=work, check=True)

    verified(work / "NK4E.z64", read_rom(args.rom), ROM_HASH)
    verified(work / "NK4E.syms.toml", args.symbols.read_bytes(), SYMS_HASH)
    verified(work / "recomp.h", (args.runtime / "recomp/recomp.h").read_bytes(), HEADER_HASH)
    (work / "librecomp").mkdir()
    shutil.copyfile(SRC.parent / "sections.h", work / "librecomp/sections.h")
    shutil.copytree(args.runtime, work / "hh")
    if args.sdl:
        (work / "sdl").symlink_to(args.sdl.resolve(strict=True))
    (work / "kirby.toml").write_text("""[input]
entrypoint = 0x80000400
rom_file_path = "NK4E.z64"
symbols_file_path = "NK4E.syms.toml"
output_func_path = "funcs"
functions_per_output_file = 32
""")
    run(args.recompiler.resolve(), "kirby.toml")
    for name in ("hooks.py", "adapt.py"):
        run(sys.executable, SRC / name)
    (work / "obj").mkdir()

    def compile_unit(src):
        run("arm-linux-gnueabihf-gcc", "-O2", "-mcpu=cortex-a7", "-mfpu=neon-vfpv4",
            "-mfloat-abi=hard", "-fno-strict-aliasing", "-fwrapv", "-ffp-contract=off",
            "-fno-pie", "-DNDEBUG", "-I.", "-Ifuncs", "-ffunction-sections",
            "-fdata-sections", "-c", src, "-o", work / "obj" / (src.stem + ".o"))

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(compile_unit, (work / "funcs").glob("*.c")))
    target = "board" if args.sdl else "test"
    run("bash", SRC / "compile.sh", target)
    run("arm-linux-gnueabihf-strip", "-o", "kirby64", target + "/kirby64")
    with args.output.open("xb") as out, (work / "kirby64").open("rb") as binary:
        shutil.copyfileobj(binary, out)
    args.output.chmod(0o700)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    for name in ("symbols", "recompiler", "runtime", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--sdl", type=Path, help="handheld SDL build directory, omit for headless")
    parser.add_argument("-j", "--jobs", type=int, default=4)
    os.umask(0o077)
    with tempfile.TemporaryDirectory(prefix="k64-") as directory:
        build(parser.parse_args(), Path(directory))
