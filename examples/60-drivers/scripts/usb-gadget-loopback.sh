#!/bin/sh
# usb-gadget-loopback.sh - build (up) or remove (down) a USB device in
# software: dummy_hcd gives a virtual UDC wired to a virtual host
# controller; a configfs gadget exposes one "Loopback" function on it, so
# the host side enumerates a new USB device 1d6b:0104.
#
#   usb-gadget-loopback.sh up|down
# SPDX-License-Identifier: BSD-3-Clause
set -eu
G=/sys/kernel/config/usb_gadget/lb

up() {
	modprobe dummy_hcd		# also loads udc-core
	modprobe libcomposite
	modprobe usb_f_ss_lb		# SourceSink + Loopback functions
	mountpoint -q /sys/kernel/config || mount -t configfs none /sys/kernel/config
	mkdir "$G"
	echo 0x1d6b > "$G/idVendor"	# Linux Foundation
	echo 0x0104 > "$G/idProduct"	# Multifunction Composite Gadget
	echo 0x0200 > "$G/bcdUSB"
	mkdir "$G/strings/0x409"
	echo "drv60" > "$G/strings/0x409/manufacturer"
	echo "loopback demo" > "$G/strings/0x409/product"
	echo "0001" > "$G/strings/0x409/serialnumber"
	mkdir "$G/functions/Loopback.0"
	echo 4096 > "$G/functions/Loopback.0/bulk_buflen"
	mkdir "$G/configs/c.1"
	echo 100 > "$G/configs/c.1/MaxPower"
	ln -s "$G/functions/Loopback.0" "$G/configs/c.1/"
	# Binding to a UDC "plugs the cable": the host enumerates the device.
	ls /sys/class/udc | head -n1 > "$G/UDC"
	echo "gadget bound to UDC $(cat "$G/UDC")"
}

down() {
	echo "" > "$G/UDC"		# unplug
	rm "$G/configs/c.1/Loopback.0"
	rmdir "$G/configs/c.1" "$G/functions/Loopback.0" "$G/strings/0x409" "$G"
	echo "gadget removed"
}

"$1"
