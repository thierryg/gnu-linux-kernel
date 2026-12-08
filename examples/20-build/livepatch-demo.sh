#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# livepatch-demo.sh KLPMOD - run in the VM. 1) samples/livepatch's
# livepatch-sample.ko replaces cmdline_proc_show(); 2) our cumulative patch
# klp_version.ko (.replace = true) replaces version_proc_show() and
# atomically drops the first patch; 3) disable and unload; 4) the shadow
# variable samples.
set -eu
klp=$1
s=/lib/modules/$(uname -r)/kernel/samples/livepatch
lp=/sys/kernel/livepatch
wait_transition() { # patch name
	while [ "$(cat "$lp/$1/transition" 2>/dev/null || echo 0)" = 1 ]; do
		sleep 0.1
	done
}
run() { echo "# $*"; "$@"; }
echo "# cat /proc/cmdline | cut -c1-60"
cut -c1-60 /proc/cmdline
run insmod "$s/livepatch-sample.ko"
wait_transition livepatch_sample
run cat /proc/cmdline
echo "# find $lp -type f | sort"
find "$lp" | sort | sed 1d
echo "# grep . $lp/livepatch_sample/{enabled,transition,replace,stack_order}"
grep . "$lp/livepatch_sample/enabled" "$lp/livepatch_sample/transition" \
	"$lp/livepatch_sample/replace" "$lp/livepatch_sample/stack_order"
run cat /proc/sys/kernel/tainted
echo "# cat /proc/version"
cat /proc/version | cut -c1-70

run insmod "$klp"
wait_transition klp_version
echo "# cat /proc/version"
cat /proc/version
echo "# cat /proc/cmdline | cut -c1-60   (livepatch_sample was replaced)"
cut -c1-60 /proc/cmdline
run ls "$lp"
run lsmod
echo "# grep . $lp/klp_version/{enabled,replace,stack_order}"
grep . "$lp/klp_version/enabled" "$lp/klp_version/replace" "$lp/klp_version/stack_order"
run rmmod livepatch_sample
echo "# echo 0 > $lp/klp_version/enabled"
echo 0 > "$lp/klp_version/enabled"
while [ -d "$lp/klp_version" ]; do sleep 0.1; done
run rmmod klp_version
echo "# cat /proc/version"
cut -c1-70 /proc/version
echo "# dmesg | grep livepatch"
dmesg | grep -E 'livepatch' | sed 's/^\[ *[0-9.]*\] //'

# Shadow variables: livepatch-shadow-mod leaks the memory of the objects it
# allocates; fix1 attaches a shadow variable holding the leaked pointer to
# each new object, so that the release path can free it; fix2 adds a
# second shadow variable (a counter) without changing the structure.
dmesg -C
run insmod "$s/livepatch-shadow-mod.ko"
sleep 3
run insmod "$s/livepatch-shadow-fix1.ko"
wait_transition livepatch_shadow_fix1
sleep 3
run insmod "$s/livepatch-shadow-fix2.ko"
wait_transition livepatch_shadow_fix2
sleep 3
for p in livepatch_shadow_fix2 livepatch_shadow_fix1; do
	echo 0 > "$lp/$p/enabled"
	while [ -d "$lp/$p" ]; do sleep 0.1; done
	rmmod "$p"
done
rmmod livepatch_shadow_mod
echo "# dmesg (shadow samples, sorted by message, counts)"
dmesg | sed 's/^\[ *[0-9.]*\] //; s/@ [0-9a-f]*/@ ADDR/g' | sort \
	| uniq -c | sort -rn | head -n 14
