#!/bin/sh
# T113Boy only. Run from UART on a sleeping, idle launcher with both radios
# enabled. Disconnect SSH and controllers first. See README for the A/B test.
set -eu
export LC_ALL=C
phy=/sys/class/net/wlan0/phy80211
id=$(cat "$phy"/rfkill*/index)
case "$id" in ''|*[!0-9]*) exit 1;; esac
soft=$phy/rfkill$id/soft
adapter_property() {
    gdbus call --system --timeout 4 --dest org.bluez --object-path /org/bluez/hci0 \
        --method "org.freedesktop.DBus.Properties.$1" org.bluez.Adapter1 Powered ${2+"$2"}
}
powered() { adapter_property Get | grep -q '<true>'; }
bt_set() { adapter_property Set "<$1>" >/dev/null; }
joined() {
    wpa_cli -i wlan0 status | awk '/^wpa_state=COMPLETED$/{c=1} /^ip_address=/{ip=1} END {exit !(c && ip)}'
}
stamp() { read -r t rest </proc/uptime; echo "$t"; }
restore() {
    rfkill unblock "$id" || :
    wpa_cli -i wlan0 reconnect >/dev/null || :
    bt_set true
}
if [ "${1:-}" = restore ]; then restore; exit; fi
mode=${1:-battery}
case "$mode" in battery|usb|check) ;; *) exit 1;; esac
sleep_check() {
    [ "$(pidof t113boy-startup)" = "$launcher" ] &&
    [ "$(cat /sys/class/graphics/fb0/pan)" = "0,0" ] &&
    head -c 2678400 /dev/fb0 | sha256sum | grep -q '^5c5424bb6e85b4238847b18e60f0faadcc3d747aa5bdbfe9ca77da7c50a8e9d4 '
}
check_radios() {
    if [ "$1" = on ]; then
        [ "$(cat "$soft")" = 0 ] && powered && joined
    else
        [ "$(cat "$soft")" = 1 ] && adapter_property Get | grep -q '<false>' &&
        [ "$(cat /sys/class/net/wlan0/operstate)" != up ]
    fi
}
check_idle() {
    if pidof t113-ftp >/dev/null || grep -qiE ':08AE +[^ ]+ +01 ' /proc/net/tcp ||
       hcitool con | grep -q 'handle'; then
        echo 'Finish SSH, FTP and Bluetooth sessions first.' >&2
        exit 1
    fi
}
sample() {
    read -r t rest </proc/uptime
    read -r mv </dev/pmhid-67-voltage
    read -r ma </dev/pmhid-67-current
    read -r mw </dev/pmhid-67-power
    read -r soc </dev/pmhid-67-soc
    [ "$soc" -ge 15 ] || exit 1
    if [ "$mode" = battery ] && { [ "$ma" -ge 0 ] || [ "$mw" -ge 0 ] ||
           grep -q '^configured' /sys/class/udc/*/state; }; then
        echo 'Battery discharge required. Use usb only to profile activity.' >&2
        exit 1
    fi
    read -r rx </sys/class/net/wlan0/statistics/rx_packets
    read -r tx </sys/class/net/wlan0/statistics/tx_packets
    read -r _ user nice sys idle io irq softirq steal rest </proc/stat
    irqs=$(awk '$NF=="xradio_irq"{r=$2+$3} $NF=="mmc1"{m=$2+$3}
        $NF=="uart1"{b=$2+$3} END {if (r=="" || m=="" || b=="") exit 1; print r "," m "," b}' /proc/interrupts)
    busy=$((user+nice+sys+irq+softirq+steal))
    echo "$mode,$block,$state,$t,$mv,$ma,$mw,$soc,$rx,$tx,$irqs,$busy,$((busy+idle+io))"
}
launcher=$(pidof t113boy-startup)
[ -n "$launcher" ] && sleep_check || { echo "Screen sleep required" >&2; exit 1; }
if [ "$mode" = check ]; then block=0; state=on; check_radios on; sample; exit; fi
check_idle
check_radios on || { echo "Both radios must be on and Wi-Fi connected" >&2; exit 1; }
echo 'supply,block,radios,seconds,mV,mA,mW,soc,rx,tx,xradio,mmc1,uart1,busy,total'
dir=$(mktemp -d /tmp/t113-sleep.XXXXXX)
flag=$dir/off
trap 'if [ -f "$flag" ]; then restore && rm -f "$flag" || :; fi' EXIT
trap 'exit 1' HUP INT TERM
block=0
for state in on off on off on; do
    block=$((block+1))
    if [ "$state" = off ]; then
        check_idle
        # Independent failsafe if the measuring shell is interrupted.
        flag=$dir/off.$block
        touch "$flag"
        (trap - EXIT HUP INT TERM; sleep 55; if [ -f "$flag" ]; then restore; fi) </dev/null >/dev/null 2>&1 &
        rfkill block "$id"
        bt_set false
    elif [ "$block" -gt 1 ]; then
        echo "wake $block start $(stamp)" >&2
        (rfkill unblock "$id" && wpa_cli -i wlan0 reconnect >/dev/null) &
        bt_set true
        powered || exit 1
        echo "wake $block bluetooth $(stamp)" >&2
        i=0
        until joined; do
            i=$((i+1))
            [ "$i" -lt 100 ] || exit 1
            sleep 0.15
        done
        echo "wake $block wifi $(stamp)" >&2
        rm -f "$flag"
    fi
    sleep_check || exit 1
    sleep 6
    check_radios "$state" || { echo "Radio check failed for $state" >&2; exit 1; }
    i=0
    while [ "$i" -le 10 ]; do
        if [ "$i" -gt 0 ]; then sleep 2; fi
        sample
        i=$((i+1))
    done
    check_radios "$state" && sleep_check || exit 1
    echo "complete $block $state $(stamp)" >&2
done
rmdir "$dir"
