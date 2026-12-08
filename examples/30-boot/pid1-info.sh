#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# pid1-info.sh - run inside the lab VM: what is special about PID 1.
#
#   sh pid1-info.sh
set -u
say() { printf '# %s\n' "$*"; }
say "PID 1 and PID 2 of this boot"
for p in 1 2; do
    printf '  pid %s: comm=%s ppid=%s\n' "$p" "$(cat /proc/$p/comm)" \
        "$(awk '/^PPid:/ { print $2 }' /proc/$p/status)"
done
say "cat /proc/1/cmdline | tr '\\0' ' '"
tr '\0' ' ' < /proc/1/cmdline; echo
say "the kernel refuses SIGKILL for init: kill -9 1"
kill -9 1 2>&1; echo "  exit status $?, PID 1 still there: $(cat /proc/1/comm)"
say "an orphan is re-parented to init (or to a subreaper)"
sh -c 'sleep 5 & echo $! > /tmp/orphan.pid'      # the parent shell exits at once
sleep 1
o=$(cat /tmp/orphan.pid)
printf '  orphan pid %s: ppid=%s (%s)\n' "$o" \
    "$(awk '/^PPid:/ { print $2 }' /proc/$o/status)" \
    "$(cat /proc/$(awk '/^PPid:/ { print $2 }' /proc/$o/status)/comm)"
kill "$o" 2>/dev/null
say "cat /proc/sys/kernel/ctrl-alt-del   # 0: SIGINT to init, else immediate reboot"
cat /proc/sys/kernel/ctrl-alt-del
