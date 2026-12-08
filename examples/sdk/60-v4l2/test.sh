#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 60-v4l2/test.sh - runs inside the lab VM, from /work/examples/sdk.
# Loads vvid, shows the sysfs ABI of the video node, streams frames with the
# raw-ioctl capture program and checks the BRIGHTNESS control effect.
set -eu
. ./test-lib.sh
D=./60-v4l2
sdk_begin vvid

sec "load: V4L2 core and videobuf2 are modules in the lab kernel"
run modprobe -a videodev videobuf2-v4l2 videobuf2-vmalloc
run insmod $D/vvid.ko
run udevadm settle
DEV=$(basename "$(ls -d /sys/bus/platform/devices/vvid/video4linux/video* | head -1)")
check "video node created" '[ -c /dev/$DEV ]'
run ls /sys/class/video4linux/
run cat /sys/class/video4linux/$DEV/name /sys/class/video4linux/$DEV/dev
run ls -l /dev/$DEV
run "lsmod | grep -E '^(vvid|videobuf2|videodev)'"

sec "stream 12 frames, brightness 200 after frame 6"
run "$D/user/vidtest /dev/$DEV 12 | tee /tmp/vid.out"
check "S_FMT adjusted to the nearest size" \
	"grep -q 'S_FMT 600x400 -> 640x480 YUYV' /tmp/vid.out"
check "white bar luma 235" "grep -q 'Y0 235' /tmp/vid.out"
check "brightness raised the luma" "grep -q 'Y0 255' /tmp/vid.out"
check "12 frames" '[ "$(grep -c "^frame seq" /tmp/vid.out)" = 12 ]'

sec "read() I/O mode: one 640x480 YUYV frame with dd"
run "dd if=/dev/$DEV bs=614400 count=1 2>/dev/null | od -An -tu1 -N8"

sec "the same device with v4l-utils (when installed)"
if command -v v4l2-ctl >/dev/null; then
	run "v4l2-ctl -d /dev/$DEV --info --list-formats-ext"
	run "v4l2-ctl -d /dev/$DEV --list-ctrls"
	run "v4l2-ctl -d /dev/$DEV --set-fmt-video=width=320,height=240,pixelformat=GREY"
	run "v4l2-ctl -d /dev/$DEV --stream-mmap --stream-count=60 --stream-to=/tmp/f.raw"
	check "60 GREY frames of 320x240" '[ "$(stat -c %s /tmp/f.raw)" = 4608000 ]'
	# -s: also stream with every I/O method; keep the summary lines only
	run "v4l2-compliance -d /dev/$DEV -s > /tmp/compl.out 2>&1 || true"
	run "grep -E '^(v4l2-compliance|Compliance test)|^Total|^Required ioctls|^Allow|^Buffer ioctls|FAIL|warn' /tmp/compl.out"
	run "grep -E '^\s+test (VIDIOC|MMAP|USERPTR|read)' /tmp/compl.out | sed 's/.*Frame #[0-9]* ([a-z]*)//' | head -40"
	check "v4l2-compliance: no failure" "grep -q 'Failed: 0, Warnings: 0' /tmp/compl.out"
else
	echo "(v4l-utils not installed in this image)"
fi

sec "unload"
run rmmod vvid
check "node gone" '[ ! -e /dev/$DEV ]'
sdk_end
