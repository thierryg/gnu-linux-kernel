# SPDX-License-Identifier: BSD-3-Clause
# usb-lib.sh - the USB test bench of the SDK (drivers 40-45), sourced by their
# test.sh after test-lib.sh. Everything runs inside ONE kernel:
#
#   gadget side                         host side
#   configfs gadget (libcomposite)      usbcore + the driver under test
#        |  usb_function(s)                  |  usb_driver / hid_driver / ...
#   dummy_udc.0  <==== dummy_hcd ====>  virtual root hub, bus N, device N-1
#
# dummy_hcd emulates both a UDC (USB device controller) and an HCD (host
# controller) and connects them in software: no USB hardware needed.
#
#   usb_bench_start                    load dummy_hcd + libcomposite, mount
#                                      configfs and debugfs
#   gadget_create G VID PID PRODUCT    /sys/kernel/config/usb_gadget/G + config c.1
#   gadget_function G TYPE.INST        create a function instance (TYPE is the
#                                      name the function module registers:
#                                      Loopback, SourceSink, acm, gser, ecm,
#                                      mass_storage, ffs, hid...), then set its
#                                      attributes
#   gadget_link G TYPE.INST            put it in configuration c.1
#   gadget_bind G / gadget_unbind G    plug / unplug (write the UDC name)
#   gadget_remove G                    tear the gadget down (reverse order)
#   usb_find VID PID                   print the sysfs name of the device (1-1)
#   usb_wait VID PID                   wait for it (enumeration is asynchronous)
#   usbmon_start BUS / usbmon_stop N   capture the bus with usbmon (text API),
#                                      print the first N lines

CFS=/sys/kernel/config/usb_gadget

usb_bench_start() {
	modprobe dummy_hcd
	modprobe libcomposite
	mountpoint -q /sys/kernel/config || mount -t configfs none /sys/kernel/config
	mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
}

# gadget_create NAME VID PID PRODUCT
gadget_create() {
	ub_g=$CFS/$1
	mkdir "$ub_g"
	echo "$2" > "$ub_g/idVendor"
	echo "$3" > "$ub_g/idProduct"
	echo 0x0200 > "$ub_g/bcdUSB"
	echo 0x0100 > "$ub_g/bcdDevice"
	mkdir "$ub_g/strings/0x409"
	echo "Linux SDK" > "$ub_g/strings/0x409/manufacturer"
	echo "$4" > "$ub_g/strings/0x409/product"
	echo "SDK0001" > "$ub_g/strings/0x409/serialnumber"
	mkdir "$ub_g/configs/c.1"
	mkdir "$ub_g/configs/c.1/strings/0x409"
	echo "config 1" > "$ub_g/configs/c.1/strings/0x409/configuration"
	echo 100 > "$ub_g/configs/c.1/MaxPower"
}

# gadget_function NAME TYPE.INSTANCE: mkdir the function, link it into c.1
gadget_function() {
	mkdir "$CFS/$1/functions/$2"
}
gadget_link() {
	ln -s "$CFS/$1/functions/$2" "$CFS/$1/configs/c.1/"
}

gadget_bind() {
	ub_udc=$(ls /sys/class/udc | head -1)
	echo "$ub_udc" > "$CFS/$1/UDC"
}

gadget_unbind() {
	echo "" > "$CFS/$1/UDC" 2>/dev/null || true
}

gadget_remove() {
	ub_g=$CFS/$1
	[ -d "$ub_g" ] || return 0
	gadget_unbind "$1"
	for ub_l in "$ub_g"/configs/c.1/*.*; do [ -L "$ub_l" ] && rm "$ub_l"; done
	rmdir "$ub_g"/configs/c.1/strings/0x409 "$ub_g"/configs/c.1
	for ub_f in "$ub_g"/functions/*; do [ -d "$ub_f" ] && rmdir "$ub_f"; done
	rmdir "$ub_g"/strings/0x409 "$ub_g"
}

# usb_find VID PID (4 hex digits each, no 0x): prints e.g. "1-1"
# (helpers use ub_* variable names: test-lib.sh uses d, n, rc)
usb_find() {
	for ub_d in /sys/bus/usb/devices/*; do
		[ -f "$ub_d/idVendor" ] || continue
		if [ "$(cat "$ub_d/idVendor")" = "$1" ] &&
		   [ "$(cat "$ub_d/idProduct")" = "$2" ]; then
			basename "$ub_d"
			return 0
		fi
	done
	return 1
}

usb_wait() {
	ub_n=${3:-50}
	while ! usb_find "$1" "$2" >/dev/null && [ "$ub_n" -gt 0 ]; do
		sleep 0.1; ub_n=$((ub_n - 1))
	done
	usb_find "$1" "$2" >/dev/null
}

# usbmon_start BUS: text capture of bus BUS ("u" = the extended text format)
usbmon_start() {
	modprobe usbmon
	cat "/sys/kernel/debug/usb/usbmon/${1}u" > /tmp/usbmon.txt &
	USBMON_PID=$!
	sleep 0.2
}

usbmon_stop() {
	sleep 0.2
	kill "$USBMON_PID" 2>/dev/null || true
	wait "$USBMON_PID" 2>/dev/null || true
	head -n "${1:-20}" /tmp/usbmon.txt
	echo "($(wc -l < /tmp/usbmon.txt) usbmon events captured)"
}
