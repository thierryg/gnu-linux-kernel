#!/bin/sh
# dyndbg.sh - dynamic debug: enable pr_debug()/dev_dbg() call sites at run
# time, per module, function, file or line, without rebuilding anything.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(dirname "$0")/..
C=/proc/dynamic_debug/control
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
dmesg -C

echo "\$ grep -c . $C           # call sites known to the kernel"
grep -c . $C
echo "\$ grep -E '^(fs/open|kernel/module/main)' $C | head -3"
grep -E '^(fs/open|kernel/module/main)' $C | head -3 || true

# dyndbg= as a module parameter enables sites before init runs
run insmod "$D/dyndbg_demo/dyndbg_demo.ko" dyndbg=+p
run grep dyndbg_demo $C
run rmmod dyndbg_demo
run insmod "$D/dyndbg_demo/dyndbg_demo.ko"
w 'echo 3 > /sys/module/dyndbg_demo/parameters/poke'   # silent
# enable one function only, with flags: f=function l=line m=module t=thread
w "echo 'func dd_apply +pflmt' > $C"
w 'echo 4 > /sys/module/dyndbg_demo/parameters/poke'
# the whole module
w "echo 'module dyndbg_demo +p' > $C"
w 'echo 5 > /sys/module/dyndbg_demo/parameters/poke'
run grep dyndbg_demo $C
# by file and line range, then turn everything off again
w "echo 'file dyndbg_demo.c line 1-25 -p' > $C"
w 'echo 6 > /sys/module/dyndbg_demo/parameters/poke'
w "echo 'module dyndbg_demo =_' > $C"
run rmmod dyndbg_demo
run dmesg
