#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 61-drm/test.sh - runs inside the lab VM, from /work/examples/sdk.
# Loads vdrm, shows the DRM sysfs/debugfs ABI, runs a modeset and page flips
# with the raw-ioctl program and checks what the "scanout engine" latched.
set -eu
. ./test-lib.sh
D=./61-drm
sdk_begin vdrm 'vdrm|\[drm\]'
S=/sys/bus/platform/devices/vdrm

sec "load: DRM core and helpers may be modules or built in"
try modprobe -a drm drm_kms_helper drm_shmem_helper
run insmod $D/vdrm.ko
run udevadm settle
CARD=$(basename "$(ls -d $S/drm/card* | head -1)")
check "DRM card created" '[ -c /dev/dri/$CARD ]'
run ls /sys/class/drm/
run "ls $S/drm"
run "cat /sys/class/drm/$CARD-Virtual-1/status /sys/class/drm/$CARD-Virtual-1/enabled"
run "wc -l < /sys/class/drm/$CARD-Virtual-1/modes"
MINOR=${CARD#card}

sec "modeset + 4 page flips with raw ioctls"
run "$D/user/kmstest /dev/dri/$CARD | tee /tmp/kms.out"
run cat $S/scanout $S/vblanks
C=/sys/class/drm/$CARD-Virtual-1
run "cat $C/status; head -3 $C/modes"
# checksum of buffer A (the first one created, the last one flipped to)
want=$(sed -n 's/.*expected checksum \([0-9a-f]*\)/\1/p' /tmp/kms.out | head -1)
check "driver checksum = buffer A checksum ($want)" "grep -q 'checksum $want' $S/scanout"
check "4 flip events" '[ "$(grep -c "flip complete" /tmp/kms.out)" = 4 ]'
check "vblank interrupts were simulated" '[ "$(cat $S/vblanks)" -gt 3 ]'

sec "atomic state as seen by debugfs"
try "grep -A3 -E '^(plane|crtc)\[' /sys/kernel/debug/dri/$MINOR/state | head -16"

sec "the same device with libdrm's modetest (when installed)"
if command -v modetest >/dev/null; then
	run "modetest -M vdrm -c | head -12"
	run "modetest -M vdrm -p | head -8"
	CONN=$(modetest -M vdrm -c | awk '/^[0-9]+\t/ {print $1; exit}')
	CRTC=$(modetest -M vdrm -p | awk '/^[0-9]+\t/ {print $1; exit}')
	run "modetest -M vdrm -s $CONN@$CRTC:1024x768 < /dev/null"
	run cat $S/scanout
else
	echo "(libdrm-tests not installed in this image)"
fi

sec "unload"
run rmmod vdrm
check "card gone" '[ ! -e /dev/dri/$CARD ]'
sdk_end
