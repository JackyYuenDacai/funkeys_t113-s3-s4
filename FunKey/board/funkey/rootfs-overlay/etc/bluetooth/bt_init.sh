# Sourced by S40bluetooth. S04modules has loaded xradio_btlpm on UART1.
HCIATTACH=/usr/bin/hciattach
HCI_PID=/run/xradio-hciattach.pid

start_hci_attach() {
	[ ! -d /sys/class/bluetooth/hci0 ] || return 0
	if [ ! -c /dev/ttyS1 ] || [ ! -s /lib/firmware/fw_xr829_bt.bin ] ||
	   [ ! -x "$HCIATTACH" ]; then
		echo "XR829 needs ttyS1, fw_xr829_bt.bin and hciattach" >&2
		return 1
	fi

	# The Xradio backend power-cycles the correct rfkill device and loads
	# firmware. It must retain the UART after attaching the H4 line discipline.
	# BlueZ's AutoEnable policy handles arrival of hci0 asynchronously.
	start-stop-daemon -S -q -o -b -m -p "$HCI_PID" -x "$HCIATTACH" \
		-- -n -t 10 ttyS1 xradio
}

stop_hci_attach() {
	[ -s "$HCI_PID" ] || return 0
	start-stop-daemon -K -q -o -p "$HCI_PID" -x "$HCIATTACH" || return 1
	rm -f "$HCI_PID"
}
