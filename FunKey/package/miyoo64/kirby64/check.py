#!/usr/bin/env python3
"""Build and run the headless Kirby 64 ARM boot test in a private directory."""
import argparse
import concurrent.futures
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

SRC = Path(__file__).resolve().parent
ROM_HASH = "2f579751d7ad2824dfd8a6141570306bfaeda1cff40139ba231c30b8591d681c"
SYMS_HASH = "7d0691bc0b072624b80fbb9dcfc952bd2627918a78d351c98289ee44c560faed"
HEADER_HASH = "d144b77e2144d0d45c034c0044b68a63afe94e3b8c6a5812a998a0f0e4d6ff28"
ROM_SIZE = 32 << 20


def read_rom(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as archive:
            files = [f for f in archive.infolist() if f.filename.lower().endswith(".z64")]
            if len(files) != 1 or files[0].file_size != ROM_SIZE:
                raise ValueError("Expected one 32 MiB .z64 file in the ZIP")
            return archive.read(files[0])
    if path.stat().st_size != ROM_SIZE:
        raise ValueError("Expected a 32 MiB US .z64 file")
    return path.read_bytes()


def verified(dest, data, expected):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Unexpected {dest.name} revision. See README.md for the pinned inputs.")
    dest.write_bytes(data)


def write_traps(work):
    # Weak definitions allow linking all overlays, including unimplemented paths.
    # If execution reaches one, fail with the service name instead of continuing.
    header = (work / "funcs/funcs.h").read_text()
    names = sorted(set(re.findall(r"^void (\w+_recomp)\(", header, re.M)))
    with (work / "traps.c").open("w") as out:
        print('#include "funcs.h"\n#include <stdio.h>', file=out)
        for name in names:
            print(f"__attribute__((weak)) void {name}(uint8_t *ram, recomp_context *ctx) {{",
                  f'fprintf(stderr, "unsupported service {name}\\n"); exit(1); }}', file=out)


def check(args, work):
    verified(work / "NK4E.z64", read_rom(args.rom), ROM_HASH)
    verified(work / "NK4E.syms.toml", args.symbols.read_bytes(), SYMS_HASH)
    verified(work / "recomp.h", args.header.read_bytes(), HEADER_HASH)
    (work / "librecomp").mkdir()
    shutil.copyfile(SRC / "sections.h", work / "librecomp/sections.h")
    (work / "kirby.toml").write_text("""[input]
entrypoint = 0x80000400
rom_file_path = "NK4E.z64"
symbols_file_path = "NK4E.syms.toml"
output_func_path = "funcs"
functions_per_output_file = 32
""")
    subprocess.run([args.recompiler.resolve(), "kirby.toml"], cwd=work, check=True)
    write_traps(work)
    cc = ["arm-linux-gnueabihf-gcc", "-O2", "-mcpu=cortex-a7", "-mfpu=neon-vfpv4",
          "-mfloat-abi=hard", "-fno-strict-aliasing", "-fwrapv", "-ffp-contract=off",
          "-fno-pie", "-I.", "-Ifuncs"]

    def compile_one(src):
        obj = src.with_suffix(".o")
        subprocess.run([*cc, "-DNDEBUG", "-c", src, "-o", obj], cwd=work, check=True)
        return obj

    sources = sorted((work / "funcs").glob("*.c"))
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        objs = list(pool.map(compile_one, sources))
    subprocess.run([*cc, "-Wall", "-Werror", "-no-pie", SRC / "boot.c", "traps.c",
                    *objs, "-lm", "-o", "boot"], cwd=work, check=True)
    subprocess.run(["qemu-arm-static", "-cpu", "cortex-a7", "-L", args.sysroot.resolve(),
                    "./boot", "NK4E.z64"], cwd=work, check=True, timeout=15)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="US .z64 or ZIP containing one .z64")
    parser.add_argument("--recompiler", type=Path, required=True)
    parser.add_argument("--symbols", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    parser.add_argument("--sysroot", type=Path, default=Path("/usr/arm-linux-gnueabihf"))
    parser.add_argument("-j", "--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("jobs must be positive")
    try:
        with tempfile.TemporaryDirectory(prefix="kirby-arm-", dir="/tmp") as tmp:
            check(args, Path(tmp))
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.SubprocessError) as exc:
        parser.exit(1, f"Kirby ARM check failed: {exc}\n")


if __name__ == "__main__":
    main()
