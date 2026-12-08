#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 44-usb-gadget/test.sh - runs in the lab VM from /work/examples/sdk.
# One composite gadget (1209:0004) built with configfs from two functions:
#   interface 0: sdkgadget.0 - the kernel function driver of this directory
#   interface 1: ffs.sdk     - FunctionFS, served by user/sdkgadget_ffs
# bound to dummy_hcd; the host side is tested from user space (usbdevfs).
set -eu
. ./test-lib.sh
. ./40-usb-bulk/bench/usb-lib.sh
D=./44-usb-gadget
H="$D/user/sdkgadget_host 1209:0004"
sdk_begin sdkgadget 'sdkgadget|functionfs|ffs|usb 1-1'

sec "configfs: a composite gadget with a kernel function and a FunctionFS one"
run usb_bench_start
run insmod $D/sdkgadget.ko
run gadget_create comp 0x1209 0x0004 \"SDK composite gadget\"
run gadget_function comp sdkgadget.0
run cat $CFS/comp/functions/sdkgadget.0/buflen $CFS/comp/functions/sdkgadget.0/qlen
run echo 1024 \> $CFS/comp/functions/sdkgadget.0/buflen
run gadget_function comp ffs.sdk
run gadget_link comp sdkgadget.0
run gadget_link comp ffs.sdk
run mkdir -p /dev/ffs-sdk
run mount -t functionfs sdk /dev/ffs-sdk
expect_fail gadget_bind comp
$D/user/sdkgadget_ffs /dev/ffs-sdk > /tmp/ffs.log 2>&1 &
FFS=$!
check "ffs endpoints created" wait_for /dev/ffs-sdk/ep2
run ls /dev/ffs-sdk
run gadget_bind comp
check "device enumerated" usb_wait 1209 0004
sleep 0.5
run find $CFS/comp -maxdepth 3 -type l -o -maxdepth 3 -name UDC \| sort
run sh ./40-usb-bulk/bench/usb-tree.sh
run "lsusb -d 1209:0004 -v | grep -E 'bNumInterfaces|\
bInterfaceNumber|iInterface|bEndpointAddress|Transfer Type'"

sec "host side, interface 0: the kernel function (bulk, interrupt, vendor requests)"
run $H info
run $H claim 0 write \"hello gadget\" read 64 status
run $H claim 0 vout 2 1 write \"hello gadget\" read 64 status
run $H claim 0 vin 1 16
expect_fail "$H claim 0 vout 2 7 | grep -q 'value 7: ok'"
run $H claim 0 vout 2 0 writex 600 read 1024 status

sec "host side, interface 1: the FunctionFS function"
run $H claim 1 write \"FunctionFS\" read 64 vin 1 6 vin 9 4
run cat /tmp/ffs.log

sec "teardown"
run gadget_unbind comp
sleep 0.3
run kill \$FFS
wait $FFS 2>/dev/null || true
run tail -3 /tmp/ffs.log
run umount /dev/ffs-sdk
run gadget_remove comp
run rmmod sdkgadget
sdk_end
