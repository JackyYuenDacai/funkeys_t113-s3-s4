#!/bin/sh
# Build in a separate directory. Never change or flash the input project.
set -eu
if [ "$#" -ne 2 ]; then
    echo "Usage: $0 path/to/l053-test new-output-directory" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$1" && pwd)
test -d "$src/Drivers/STM32L0xx_HAL_Driver"
mkdir "$2"
cd "$2"
ln -s "$src/Drivers" Drivers
cp -R "$src/Core" .
mkdir power-fix
cp -R "$src/power-fix/tests" power-fix/
for file in test.sh build.sh verify.py STM32L053C8.ld; do
    cp "$src/power-fix/$file" power-fix/
done
# The original CubeMX files use CRLF. Normalize only the files in the diff.
for file in Core/Inc/sys_def.h Core/Inc/sys_func.h Core/Src/main.c Core/Src/sys_func.c power-fix/tests/test.c; do
    sed -i 's/\r$//' "$file"
done
patch -p1 --batch --forward --fuzz=0 < "$here/off-state.diff"
sh power-fix/test.sh
bash power-fix/build.sh
python3 power-fix/verify.py
sha256sum power-fix/build/T113Boy-L053.bin
