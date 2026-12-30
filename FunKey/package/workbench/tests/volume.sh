#!/bin/sh
# Exercise the shipped command without accessing ALSA or the boot environment.
set -eu
volume=$(dirname "$0")/../../../board/funkey/rootfs-overlay/usr/local/sbin/volume
fixture=$(mktemp -d)
export fixture
trap 'rm -f "$fixture"/amixer "$fixture"/fw_printenv "$fixture"/fw_setenv "$fixture"/notif "$fixture"/level "$fixture"/log; rmdir "$fixture"' EXIT
cat > "$fixture/amixer" <<'EOF'
#!/bin/sh
[ "$1 $2 $3 $4" = "-q -c audiocodec cset" ] || exit 1
printf '%s %s\n' "$5" "$6" >> "$fixture/log"
[ "$5 $6" != "${FAIL_MIXER:-}" ]
EOF
cat > "$fixture/fw_printenv" <<'EOF'
#!/bin/sh
cat "$fixture/level"
EOF
cat > "$fixture/fw_setenv" <<'EOF'
#!/bin/sh
[ "$1" = volume ] && [ -z "${FAIL_SAVE:-}" ] || exit 1
echo "$2" > "$fixture/level"
echo "stored $2" >> "$fixture/log"
EOF
printf '#!/bin/sh\nexit 0\n' > "$fixture/notif"
chmod +x "$fixture"/amixer "$fixture"/fw_printenv "$fixture"/fw_setenv "$fixture"/notif
export PATH="$fixture:$PATH"
echo 25 > "$fixture/level"
sh "$volume" down
[ "$(sh "$volume" get)" = 0 ]
[ "$(cat "$fixture/log")" = "name=Soft Volume Master 0,0
name=Headphone volume 0
name=Headphone Switch on
stored 0" ]
: > "$fixture/log"
sh "$volume" set 0
[ "$(cat "$fixture/log")" = "name=Soft Volume Master 0,0
name=Headphone volume 0
name=Headphone Switch on" ]
: > "$fixture/log"
sh "$volume" set 1
[ "$(cat "$fixture/log")" = "name=Headphone volume 0
name=Headphone Switch on
name=Soft Volume Master 255,255
stored 1" ]
sh "$volume" set 100
sh "$volume" up
[ "$(sh "$volume" get)" = 100 ]
if FAIL_MIXER='name=Soft Volume Master 0,0' sh "$volume" set 0; then exit 1; fi
[ "$(sh "$volume" get)" = 100 ]
sh "$volume" set 0
if FAIL_SAVE=1 sh "$volume" set 70; then exit 1; fi
[ "$(sh "$volume" get)" = 0 ]
[ "$(tail -n 3 "$fixture/log")" = "name=Soft Volume Master 0,0
name=Headphone volume 0
name=Headphone Switch on" ]
for bad in -1 101 a 0x1; do
    if sh "$volume" set "$bad" 2>/dev/null; then exit 1; fi
done
echo "Volume and mute tests passed"
