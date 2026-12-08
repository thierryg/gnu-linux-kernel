#!/bin/sh
# scx-demo.sh - load a BPF scheduler with sched_ext (6.12+) for a few
# seconds: the in-tree example tools/sched_ext/scx_simple (global weighted
# vtime queue), built by run.sh. Shows the sysfs state and task policies.
# usage: scx-demo.sh PATH/TO/scx_simple   (root)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
SCX=$1
S=/sys/kernel/sched_ext
show() {
    printf '  state=%s switch_all=%s enable_seq=%s' "$(cat $S/state)" \
        "$(cat $S/switch_all)" "$(cat $S/enable_seq)"
    [ -r $S/root/ops ] && printf ' root/ops=%s' "$(cat $S/root/ops)"
    echo
}
echo "before:"; show
"$SCX" > /tmp/scx.out 2>&1 &
pid=$!
sleep 1
echo "while scx_simple runs:"; show
sh -c 'while :; do :; done' & hog=$!
sleep 2
printf '  a new CPU hog: policy %s, ext.enabled %s (ps cls:%s)\n' \
    "$(awk '/^policy/ {print $3}' /proc/$hog/sched)" \
    "$(awk '/^ext.enabled/ {print $3}' /proc/$hog/sched)" "$(ps -o cls= -p $hog)"
printf '  init (pid 1): ext.enabled %s\n' \
    "$(awk '/^ext.enabled/ {print $3}' /proc/1/sched)"
kill $hog
kill -INT $pid
wait $pid || true
echo "scx_simple output:"; sed 's/^/  /' /tmp/scx.out
echo "after:"; show
dmesg | grep -i sched_ext | sed 's/^\[[ 0-9.]*\] /  dmesg: /'
