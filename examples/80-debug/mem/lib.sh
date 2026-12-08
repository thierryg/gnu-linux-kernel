# lib.sh - helpers for the memory-debugging scripts (sourced).
# SPDX-License-Identifier: BSD-3-Clause
D=$(cd "$(dirname "$0")/.." && pwd)
C=/sys/kernel/debug/memdebug_demo/cmd
run() { echo "\$ $*"; "$@"; }
w() { echo "\$ $*"; sh -c "$*"; }
md() { echo "\$ echo $* > $C"; sh -c "echo $* > $C" || echo "  -> write failed or writer died ($?)"; }
load() { lsmod | grep -q memdebug_demo || insmod "$D/memdebug_demo/memdebug_demo.ko"; }
