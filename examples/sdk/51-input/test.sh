#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# test.sh - 51-input: runs inside the lab VM, from /work/examples/sdk.
# Keypad: identity, capabilities, keymap remap, LED, key events, runtime PM
# through inhibit. Joystick: polled axes. uinput: a user-space input device.
set -eu
. ./test-lib.sh
D=./51-input
sdk_begin vinput 'vinput'
mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
DBG=/sys/kernel/debug/vinput
PM=/sys/bus/platform/devices/vinput/power

# input class directory (inputN) of the device named $1
input_of() {
	for i in /sys/class/input/input*; do
		[ "$(cat "$i/name")" = "$1" ] && { basename "$i"; return 0; }
	done
	return 1
}
event_of() { basename "$(ls -d /sys/class/input/"$1"/event*)"; }

sec "load: one platform device, two input devices"
run insmod $D/vinput.ko
KP=$(input_of "vinput keypad")
JS=$(input_of "vinput joystick")
KPEV=/dev/input/$(event_of "$KP")
JSEV=/dev/input/$(event_of "$JS")
run "grep -A9 'vinput keypad' /proc/bus/input/devices"
run "ls /sys/class/input/$KP"
run "(cd /sys/class/input/$KP/capabilities && grep . ev key msc led)"
# the console keyboard handler (kbd) and input-leds opened the keypad
run cat $PM/runtime_status

sec "keypad: remap scancode 6 (KEY_A=30) to KEY_X=45, Caps Lock LED, 4 keys"
$D/user/evdump "$KPEV" 4 -k 6 45 -l 1 1 > /tmp/kp.out 2>&1 &
pid=$!
sleep 0.5
run "echo '0 1' > $DBG/key"
run "echo '0 0' > $DBG/key"
run "echo '6 1' > $DBG/key"
run "echo '6 0' > $DBG/key"
run "wait $pid"
echo "\$ $D/user/evdump $KPEV 4 -k 6 45 -l 1 1"
cat /tmp/kp.out
check "remapped key reported as KEY_X" 'grep -q "EV_KEY code 45 value 1" /tmp/kp.out'

sec "inhibit: close() is called although kbd, leds and evdump hold it open"
$D/user/evdump "$KPEV" 1 > /tmp/kp2.out 2>&1 &
pid=$!
sleep 0.5
run "echo 1 > /sys/class/input/$KP/inhibited"
sleep 0.2
run cat $PM/runtime_status
check "inhibited keypad is runtime-suspended" \
	'[ "$(cat $PM/runtime_status)" = suspended ]'
expect_fail "echo '7 1' > $DBG/key"
run "echo 0 > /sys/class/input/$KP/inhibited"
run cat $PM/runtime_status
run "echo '7 1' > $DBG/key"
run "wait $pid"
run "tail -3 /tmp/kp2.out"
run "echo '7 0' > $DBG/key"
run cat $DBG/state

sec "joystick: polled every 20 ms while open"
run "(cd /sys/class/input/$JS && grep . poll min max)"
$D/user/evdump "$JSEV" 3 > /tmp/js.out 2>&1 &
pid=$!
sleep 0.5
run "echo '700 300 1' > $DBG/joy"
run "wait $pid"
echo "\$ $D/user/evdump $JSEV 3"
cat /tmp/js.out
run "echo 50 > /sys/class/input/$JS/poll"
run cat /sys/class/input/$JS/poll
expect_fail "echo 5 > /sys/class/input/$JS/poll"

sec "uinput: an input device implemented in user space"
try modprobe uinput
if [ -c /dev/uinput ]; then
	rm -f /tmp/ui.fifo
	mkfifo /tmp/ui.fifo
	$D/user/uinput_demo "uinput demo" < /tmp/ui.fifo > /tmp/ui.out 2>&1 &
	upid=$!
	exec 3> /tmp/ui.fifo
	n=50
	until grep -q created /tmp/ui.out || [ $n -eq 0 ]; do
		sleep 0.1; n=$((n - 1))
	done
	node=$(sed -n 's/.*: \(\/dev\/input\/event[0-9]*\)/\1/p' /tmp/ui.out)
	$D/user/evdump "$node" 3 > /tmp/ue.out 2>&1 &
	epid=$!
	sleep 0.3
	echo go >&3
	run "wait $epid"
	exec 3>&-
	run "wait $upid"
	echo "\$ $D/user/uinput_demo 'uinput demo'"
	cat /tmp/ui.out
	echo "\$ $D/user/evdump $node 3"
	cat /tmp/ue.out
else
	echo "SKIP uinput: CONFIG_INPUT_UINPUT is not enabled in this kernel"
fi

sec "unload"
run rmmod vinput
check "devices gone" '! grep -q vinput /proc/bus/input/devices'
sdk_end
