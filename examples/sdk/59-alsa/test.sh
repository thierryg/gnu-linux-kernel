#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# 59-alsa/test.sh - runs inside the lab VM, from /work/examples/sdk.
# Loads vsnd, shows the ALSA procfs/devfs ABI, then plays and captures with
# the raw-ioctl test program and checks what the virtual hardware saw.
set -eu
. ./test-lib.sh
D=./59-alsa
sdk_begin vsnd

sec "load: the module creates its own platform device (like snd-dummy)"
# snd/snd-pcm/snd-timer are modules or built in, depending on the image
try modprobe snd-pcm
run insmod $D/vsnd.ko
run udevadm settle
CARD=$(sed -n 's/^ *\([0-9]*\) \[.*\]: vsnd .*/\1/p' /proc/asound/cards)
check "card registered" '[ -n "$CARD" ]'
P=/proc/asound/card$CARD
run cat /proc/asound/cards /proc/asound/pcm
run ls /dev/snd
run "readlink /sys/class/sound/controlC$CARD/device"
run cat $P/pcm0p/info

sec "control, playback and capture with raw ioctls (Capture Volume 50)"
run "$D/user/pcmtest $CARD 50 | tee /tmp/pcm.out"
run cat $P/vsnd
check "playback peak seen by the hardware" "grep -q 'playback_last_peak 12345' $P/vsnd"
check "8 playback periods" "grep -q 'playback_periods 8' $P/vsnd"
check "capture sawtooth at 50 %" "grep -q 'min -16384 max 16256' /tmp/pcm.out"
check "96 kHz refused" "grep -q 'refused, as expected' /tmp/pcm.out"
run cat $P/pcm0c/sub0/status

sec "the same card with alsa-utils (when installed)"
if command -v aplay >/dev/null; then
	run "aplay -l"
	run "amixer -c $CARD cset name='Capture Volume' 25"
	run "aplay -D hw:$CARD,0 -f S16_LE -r 48000 -c 2 -d 1 /dev/zero"
	run "arecord -D hw:$CARD,0 -f S16_LE -r 8000 -c 1 -d 1 -t raw /tmp/cap.raw"
	run "od -An -td2 -N16 /tmp/cap.raw"
	run cat $P/vsnd
	check "arecord got 1 s at 8 kHz mono" '[ "$(stat -c %s /tmp/cap.raw)" = 16000 ]'
else
	echo "(alsa-utils not installed in this image)"
fi

sec "unload"
run rmmod vsnd
check "card gone" "! grep -q vsnd /proc/asound/cards"
sdk_end
