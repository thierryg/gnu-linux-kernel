#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# taint.sh - decode the kernel taint mask.
#
#   sh taint.sh            decode /proc/sys/kernel/tainted, then list the
#                          modules whose /sys/module/<m>/taint is not empty
#   sh taint.sh VALUE      decode VALUE (e.g. a number copied from a bug report)
#
# Bits, letters and meanings: kernel/panic.c taint_flags[] and
# Documentation/admin-guide/tainted-kernels.rst (7.3: 20 flags, bits 0-19).
set -eu
v=${1:-$(cat /proc/sys/kernel/tainted)}
flags='P:PROPRIETARY_MODULE:proprietary module was loaded (G when clear)
F:FORCED_MODULE:module was force loaded
S:CPU_OUT_OF_SPEC:kernel running on an out of specification system
R:FORCED_RMMOD:module was force unloaded
M:MACHINE_CHECK:processor reported a Machine Check Exception
B:BAD_PAGE:bad page referenced or unexpected page flags
U:USER:taint requested by user space
D:DIE:kernel died recently (OOPS or BUG)
A:OVERRIDDEN_ACPI_TABLE:ACPI table overridden by user
W:WARN:kernel issued a warning
C:CRAP:staging driver was loaded
I:FIRMWARE_WORKAROUND:workaround for a platform firmware bug applied
O:OOT_MODULE:externally-built (out-of-tree) module was loaded
E:UNSIGNED_MODULE:unsigned module was loaded
L:SOFTLOCKUP:soft lockup occurred
K:LIVEPATCH:kernel has been live patched
X:AUX:auxiliary taint, defined for and used by distributions
T:RANDSTRUCT:kernel built with the struct randomization plugin
N:TEST:an in-kernel test has been run
J:FWCTL:user space used a mutating debug operation in fwctl'
echo "taint value: $v"
[ "$v" -eq 0 ] && { echo "  0: not tainted"; }
bit=0
echo "$flags" | while IFS=: read -r letter name text; do
    if [ $(( (v >> bit) & 1 )) -eq 1 ]; then
        printf '  bit %2d %7d  %s  %-20s %s\n' "$bit" $((1 << bit)) "$letter" "$name" "$text"
    fi
    bit=$((bit + 1))
done
# the two forms printed by print_tainted() and print_tainted_verbose() in
# kernel/panic.c: one column per flag (' ', or 'G' for bit 0, when clear), and
# "[P]=PROPRIETARY_MODULE, ..." used by oops/WARN reports
if [ "$v" -ne 0 ]; then
    echo "$flags" | awk -F: -v v="$v" '{
        b = NR - 1; set = int(v / 2^b) % 2
        s = s (set ? $1 : (b == 0 ? "G" : " "))
        if (set) { l = l sep "[" $1 "]=" $2; sep = ", " } }
        END { printf "  short:   \"Tainted: %s\"\n  verbose: \"Tainted: %s\"\n", s, l }'
fi
if [ $# -eq 0 ]; then
    for m in /sys/module/*/taint; do
        t=$(cat "$m" 2>/dev/null) || continue
        [ -n "$t" ] && echo "  module $(basename "$(dirname "$m")"): taint '$t'"
    done
    true
fi
