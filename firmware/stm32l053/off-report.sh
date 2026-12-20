#!/bin/sh
# Read the immutable SW1 wake snapshot once Linux is up.
set -eu
read_reg() {
    value=$(i2cget -f -y 0 0x67 "$1" "$2") || exit 1
    case "$value" in 0x[0-9a-fA-F][0-9a-fA-F]|0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]) ;; *) exit 1;; esac
    printf '%d\n' "$value"
}
# Some i2cget builds interpret bare register numbers as hexadecimal.
version=$(read_reg 0x03 b)
[ "$version" = 177 ] || { echo 'Unsupported power firmware' >&2; exit 1; }
flags=$(read_reg 0x02 b)
printf 'Power flags 0x%02x\n' "$flags"
if [ $((flags & 128)) != 0 ]; then echo 'Warning: shutdown marker write or clear failed'; fi
[ $((flags & 3)) = 3 ] || { echo 'No qualified SW1 wake on this boot'; exit 0; }
if [ $((flags & 4)) = 4 ]; then
    echo 'Controller reset while locked. Recovery kept 5 V enabled.'
else
    echo 'Direct SW1 wake after a 5 V shutdown request.'
fi
[ $((flags & 8)) = 8 ] || { echo 'Wake sample unavailable'; exit 0; }
before=$(read_reg 0x04 w)
after=$(read_reg 0x06 w)
ma=$(read_reg 0x08 w)
mv=$(read_reg 0x0a w)
soc=$(read_reg 0x0c w)
if [ "$ma" -ge 32768 ]; then ma=$((ma - 65536)); fi
if [ "$before" != 65535 ]; then
    printf 'Before shutdown %d mAh, at wake %d mAh, estimated loss %d mAh\n' "$before" "$after" "$((before-after))"
fi
printf 'First gauge sample at wake %d%%, %d mV, %d mA\n' "$soc" "$mv" "$ma"
