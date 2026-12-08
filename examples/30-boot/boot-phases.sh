#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# boot-phases.sh - timestamps of the main steps of a boot, from a kernel log
# printed with printk timestamps (CONFIG_PRINTK_TIME=y or printk.time=1).
#
#   sh boot-phases.sh LOGFILE
set -eu
awk '
function stamp(line) { if (match(line, /^\[ *[0-9]+\.[0-9]+\]/)) {
    s = substr(line, RSTART + 1, RLENGTH - 2); gsub(/ /, "", s); return s } return "" }
function mark(re, label) { if (!(label in seen) && $0 ~ re) { seen[label] = 1
    printf "  %12s s  %s\n", stamp($0), label } }
{
    mark("Linux version",                       "start_kernel(): banner printed")
    mark("Kernel command line:",                "command line parsed (setup_arch done)")
    mark("Calibrating delay loop",              "calibrate_delay(): BogoMIPS")
    mark("smp: Brought up",                     "secondary CPUs online (smp_init)")
    mark("Memory: .*available",                 "page_alloc_init_late(): \"Memory:\" summary")
    mark("clocksource: Switched to",            "high-resolution clocksource selected")
    mark("entering initcall level: pure",       "do_initcalls(): level 0 (pure)")
    mark("entering initcall level: device",     "do_initcalls(): level 6 (device)")
    mark("entering initcall level: late",       "do_initcalls(): level 7 (late)")
    mark("Unpacking initramfs|Trying to unpack rootfs", "initramfs unpacking (populate_rootfs)")
    mark("Freeing initrd memory",               "initramfs unpacked, initrd memory freed")
    mark("Freeing unused kernel image",         "free_initmem(): __init memory released")
    mark("Write protecting the kernel",         "mark_readonly(): kernel text/rodata read-only")
    mark("Run .* as init process",              "run_init_process(): exec of PID 1")
}' "$1"
