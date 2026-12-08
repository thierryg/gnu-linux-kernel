#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 23-rust-pci: runs inside the lab VM (with -device edu).
set -eu
. ./test-lib.sh
D=./23-rust-pci
sdk_begin sdk_rust_pci
BDF=$(basename "$(dirname "$(grep -l 0x11e8 /sys/bus/pci/devices/*/device)")")
echo "edu device at $BDF"

sec "the module: a Rust object file linked against the kernel crate"
run "modinfo $D/sdk_rust_pci.ko | grep -E '^(name|alias|description|license|vermagic)'"
run "grep -c 'CONFIG_RUST=y' /proc/config.gz 2>/dev/null || zcat /proc/config.gz | grep '^CONFIG_RUST='"

sec "load: probe, factorials and DMA round trip run in probe()"
run insmod $D/sdk_rust_pci.ko
wait_for /sys/bus/pci/drivers/sdk_rust_pci/$BDF
run "ls /sys/bus/pci/drivers/sdk_rust_pci/ | grep 0000"
run "lspci -k -s $BDF | grep -E 'driver|modules'"
run "grep sdk_rust_pci /proc/iomem | sed 's/^ *//'"

sec "unbind, bind, unload"
run "echo $BDF > /sys/bus/pci/drivers/sdk_rust_pci/unbind"
run "echo $BDF > /sys/bus/pci/drivers/sdk_rust_pci/bind"
run rmmod sdk_rust_pci
check "BAR released" '! grep -q sdk_rust_pci /proc/iomem'
sdk_end
