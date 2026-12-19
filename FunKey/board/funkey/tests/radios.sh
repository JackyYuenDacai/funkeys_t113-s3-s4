#!/bin/sh
# Exercise the BusyBox boot scripts with a private filesystem and stub commands.
# Run with "sh FunKey/board/funkey/tests/radios.sh" from the checkout.
set -eu

board=$(cd "$(dirname "$0")/.." && pwd)
overlay=$board/rootfs-overlay
root=$(mktemp -d /tmp/funkey-radios.XXXXXX)
case "$root" in /tmp/funkey-radios.??????) ;; *) exit 1 ;; esac
trap 'rm -rf "$root"' EXIT
trap 'exit 1' HUP INT TERM
export root
mkdir -p "$root/bin" "$root/dev" "$root/etc/init.d" "$root/etc/bluetooth" \
    "$root/etc/sysconfig" "$root/lib/firmware" "$root/mnt" "$root/proc" \
    "$root/run" "$root/sbin" "$root/sys/class/bluetooth" "$root/sys/class/net" \
    "$root/usr/bin" "$root/usr/sbin" "$root/usr/libexec/bluetooth" "$root/var/run/dhcpcd"

# Normalize the Windows checkout and stand in for the character device.
for file in etc/init.d/S04modules etc/init.d/S40bluetooth etc/init.d/S40network \
            etc/init.d/S41dhcpcd etc/init.d/S50dropbear etc/dhcpcd.exit-hook etc/rc.local \
            etc/bluetooth/bt_init.sh etc/bluetooth/main.conf etc/sysconfig/modules etc/wpa_supplicant.conf; do
    tr -d '\r' < "$overlay/$file" |
        sed -E -e 's#-c /dev/ttyS1#-e /dev/ttyS1#g' \
            -e "s#/(dev|etc|lib|mnt|proc|run|sbin|sys|usr|var)/#$root/\1/#g" \
            > "$root/$file"
done
mv "$root/etc/init.d/S50dropbear" "$root/etc/init.d/S42dropbear"
chmod +x "$root"/etc/init.d/*
touch "$root/proc/modules" "$root/dev/null" "$root/etc/dhcpcd.conf"
: > "$root/log"

# No service commands from the host PATH can run in these tests.
cat > "$root/mock" <<'MOCK'
#!/bin/sh
set -eu
cmd=${0##*/}
case "$cmd" in
    awk|basename|cat|flock|grep|mkdir|readlink|rm|sed) exec /usr/bin/"$cmd" "$@" ;;
    date)
        if [ "$1" = +%s ]; then echo "$test_epoch"; exit 0; fi ;;
    ntpd)
        echo "ntpd $*" >> "$root/log"
        [ ! -e "$root/ntp-offline" ]
        exit $? ;;
    egrep) exec /usr/bin/grep -E "$@" ;;
    wpa_cli)
        [ "$*" = "-i wlan0 ping" ] && [ -s "$root/run/wpa_supplicant-wlan0.pid" ] || exit 1
        echo PONG
        exit 0 ;;
    dhcpcd) if [ "$1" = -P ]; then echo "$root/var/run/dhcpcd/pid"; exit 0; fi ;;
    usleep)
        if [ -f "$root/late-sdio" ]; then
            /usr/bin/mkdir -p "$root/sys/class/net/wlan0"
        fi
        echo "usleep $*" >> "$root/log"
        exit 0 ;;
    sleep) exit 0 ;;
    start-stop-daemon)
        action=$1
        shift
        pid= exe= background= makepid=
        while [ "$#" -gt 0 ]; do
            case "$1" in
                -m) makepid=yes ;;
                -b) background=yes ;;
                -p) pid=$2; shift ;;
                -x|--exec) exe=$2; shift ;;
                --) shift; break ;;
            esac
            shift
        done
        case "$pid" in "$root"/*) ;; *) exit 2 ;; esac
        case "$exe" in "$root"/*) ;; *) exit 2 ;; esac
        case "$action" in
            -S) case "$exe" in
                    */hciattach|*/bluetoothd) [ "$background" = yes ] && [ "$makepid" = yes ] || exit 2 ;;
                esac
                [ ! -s "$pid" ] || exit 0
                echo 99999999 > "$pid"
                exec "$exe" "$@" ;;
            -K) [ -s "$pid" ] || exit 0
                echo "stop ${exe##*/} $pid" >> "$root/log"
                /usr/bin/rm -f "$pid"
                exit 0 ;;
            *) exit 2 ;;
        esac ;;
esac
echo "$cmd $*" >> "$root/log"
if [ "$cmd $*" = "ip -4 -o addr show dev usb0 scope global" ]; then
    [ -f "$root/usb-lease" ] || exit 0
    echo "2: usb0    inet 192.168.137.2/24 brd 192.168.137.255 scope global usb0"
fi
if [ "$cmd" = wpa_supplicant ]; then
    while [ "$#" -gt 0 ]; do
        if [ "$1" = -P ]; then
            case "$2" in "$root"/*) echo 99999999 > "$2"; exit 0 ;; esac
        fi
        shift
    done
    exit 2
fi
MOCK
chmod +x "$root/mock"
for file in bin/awk bin/basename bin/cat bin/readlink bin/sed bin/egrep bin/grep bin/mkdir bin/rm bin/usleep \
            bin/sleep bin/modprobe bin/rfkill bin/ip bin/start-stop-daemon bin/date bin/flock bin/logger \
            usr/sbin/ntpd \
            sbin/ifup sbin/ifdown sbin/dhcpcd usr/bin/hciattach usr/sbin/wpa_cli usr/sbin/dropbear \
            usr/libexec/bluetooth/bluetoothd usr/sbin/wpa_supplicant; do
    cp "$root/mock" "$root/$file"
done

stub_path="$root/bin:$root/sbin:$root/usr/sbin"
service() {
    PATH="$stub_path" /bin/sh "$root/etc/init.d/$1" "$2"
}

hook() {
    # Only tests wait for background time sync before inspecting its log.
    PATH="$stub_path" interface=$1 reason=$2 /bin/sh -c '. "$root/etc/dhcpcd.exit-hook"; wait'
}

expect() {
    actual=$(grep -Ec "$2" "$root/log" || :)
    if [ "$actual" -ne "$1" ]; then
        cat "$root/log" >&2
        echo "Expected $1 calls matching $2, got $actual" >&2
        exit 1
    fi
}

grep -qx 'CONFIG_NTPD=y' "$board/busybox.config"
PATH="$stub_path" test_epoch=7 /bin/sh -e "$root/etc/rc.local"
PATH="$stub_path" test_epoch=1800000000 /bin/sh -e "$root/etc/rc.local"
expect 1 '^date -u -s 2024-05-10 00:00:00$'

grep -qx 'AutoEnable=true' "$root/etc/bluetooth/main.conf"
grep -q '^ctrl_interface=' "$root/etc/wpa_supplicant.conf"
if grep -Eq '^[[:space:]]*network[[:space:]]*=' "$root/etc/wpa_supplicant.conf"; then
    echo "The factory profile must not connect to unknown networks" >&2
    exit 1
fi

# Simulate the SDIO probe finishing just after the module is loaded.
mkdir -p "$root/sys/module/xr829"
touch "$root/dev/ttyS1" "$root/late-sdio"
echo firmware > "$root/lib/firmware/fw_xr829_bt.bin"
service S04modules start
service S40bluetooth start
service S40network start
service S41dhcpcd start
service S42dropbear start
expect 1 '^modprobe xr829$'
expect 1 '^modprobe xradio_btlpm$'
expect 1 '^bluetoothd -n$'
expect 1 '^hciattach -n -t 10 ttyS1 xradio$'
expect 1 '^usleep 100000$'
expect 1 '^rfkill unblock wlan$'
expect 1 '^ip link set dev wlan0 up$'
expect 1 '^wpa_supplicant .* -i wlan0 -D nl80211 -c .*/etc/wpa_supplicant.conf$'
expect 1 '^dhcpcd -b -C wpa_supplicant -z wlan0 '
expect 1 '^ifup lo$'
expect 0 'usb0|^ifup -a|^dropbear '

service S40bluetooth start
service S40network start
expect 1 '^hciattach '
expect 1 '^wpa_supplicant '
service S41dhcpcd stop
service S40network stop
service S40bluetooth stop
expect 1 '^stop hciattach .*/xradio-hciattach.pid$'
expect 1 '^stop wpa_supplicant '
expect 1 '^ip link set dev wlan0 down$'
expect 1 '^stop dhcpcd .*/var/run/dhcpcd/pid$'

: > "$root/log"
mkdir "$root/sys/class/bluetooth/hci0"
touch "$root/mnt/usbnet"
service S40bluetooth start
service S40network start
service S41dhcpcd start
service S42dropbear start
expect 0 '^hciattach '
expect 1 '^ifup -a'
expect 1 '^dhcpcd -b -C wpa_supplicant -z wlan0,usb0 '
expect 0 '^dropbear '
touch "$root/usb-lease"
echo 1 > "$root/sys/class/net/wlan0/carrier"
hook wlan0 CARRIER
hook wlan0 IPV4LL
expect 0 '^ntpd '
hook wlan0 BOUND
expect 1 '^ntpd -n -q -p time.google.com$'
expect 1 '^logger -t t113boy-time Clock synchronized'
expect 0 '^dropbear '
hook usb0 BOUND
expect 1 '^dropbear .*[-]p 192\.168\.137\.2:22( |$)'
hook usb0 NOCARRIER
expect 1 '^stop dropbear '
expect 1 '^ntpd '
(
    flock -n 8
    hook wlan0 RENEW
) 8>"$root/run/t113boy-time.lock"
expect 1 '^ntpd '
touch "$root/ntp-offline"
hook wlan0 REBOOT
expect 4 '^ntpd '
expect 1 '^logger -t t113boy-time NTP unavailable'
rm "$root/ntp-offline"
hook wlan0 REBIND6
expect 5 '^ntpd '
echo 0 > "$root/sys/class/net/wlan0/carrier"
hook wlan0 RENEW
expect 5 '^ntpd '
rm "$root/sys/class/net/wlan0/carrier"
service S41dhcpcd stop
service S40network stop
service S40bluetooth stop
expect 0 '^stop hciattach '

: > "$root/log"
rmdir "$root/sys/class/bluetooth/hci0" "$root/sys/class/net/wlan0"
rm "$root/mnt/usbnet" "$root/lib/firmware/fw_xr829_bt.bin" "$root/late-sdio"
echo "Testing missing firmware and hardware. Both startups should fail."
if service S40bluetooth start; then exit 1; fi
if service S40network start; then exit 1; fi
service S41dhcpcd start
expect 10 '^usleep 100000$'
expect 0 '^hciattach |^wpa_supplicant |^dhcpcd '
echo "Radio startup checks passed"
