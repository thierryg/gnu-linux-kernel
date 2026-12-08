#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# cmdline-decode.sh - split a kernel command line into words the way the
# kernel does (next_arg() in lib/cmdline.c: spaces separate words, double
# quotes protect spaces in values) and say who consumes each word.
#
#   sh cmdline-decode.sh ["command line"]     (default: /proc/cmdline)
#
# Rules of init/main.c and kernel/params.c, in order:
#   - words after "--" are arguments for init (argv[1..]);
#   - BOOT_IMAGE=... and kexec are bootloader identifiers, ignored;
#   - "mod.param=value": a module parameter. Applied by the kernel if mod is
#     built in, else left in /proc/cmdline for modprobe (kmod reads it);
#   - early_param()/__setup()/core_param() names are kernel options;
#   - any other "name=value" becomes an environment variable of init, any
#     other bare word an argument of init.
# The list of kernel option names below is a sample, not exhaustive: the real
# list is every __setup()/early_param() in the build (see kernel-parameters.txt).
set -eu
line=${1:-$(cat /proc/cmdline)}
known=" console earlycon root rootfstype rootflags rootwait ro rw init rdinit
 initrd mem memmap quiet debug loglevel ignore_loglevel panic nokaslr kaslr
 maxcpus nr_cpus isolcpus nohz_full rcu_nocbs mitigations nosmp noapic acpi
 initcall_debug initcall_blacklist log_buf_len dyndbg bootconfig
 trace_event ftrace lockdown module.sig_enforce selinux apparmor lsm security
 crashkernel nomodeset video vga net.ifnames resume hibernate idle noinitrd
 rd.break systemd.unit "
echo "$line" | awk -v known="$known" '
BEGIN { n = split(known, k, /[ \n]+/); for (i = 1; i <= n; i++) if (k[i] != "") K[k[i]] = 1 }
{
    s = $0; nw = 0
    # tokenizer: quotes may appear anywhere in a word ("a b" or x="a b")
    while (length(s) > 0) {
        sub(/^[ \t]+/, "", s); if (s == "") break
        w = ""; q = 0
        while (length(s) > 0) {
            c = substr(s, 1, 1)
            if (c == "\"") { q = !q; w = w c; s = substr(s, 2); continue }
            if (!q && (c == " " || c == "\t")) break
            w = w c; s = substr(s, 2)
        }
        word[++nw] = w
    }
    dash = 0
    for (i = 1; i <= nw; i++) {
        w = word[i]
        if (!dash && w == "--") { dash = 1; printf "  %-34s %s\n", w, "end of kernel options"; continue }
        name = w; sub(/=.*/, "", name)
        hasval = (index(w, "=") > 0)
        if (dash) who = "init argument (after --)"
        else if (name == "BOOT_IMAGE" || name == "kexec") who = "bootloader identifier, ignored"
        else if (name in K) who = "kernel option"
        else if (name ~ /^[A-Za-z0-9_-]+\.[A-Za-z0-9_.-]+$/) {
            mod = name; sub(/\..*/, "", mod); par = name; sub(/^[^.]*\./, "", par)
            who = "module parameter " mod "." par
            gsub(/-/, "_", mod)
            f = "/sys/module/" mod "/parameters/" par
            if ((getline v < f) > 0) who = who " (now " v ")"
            else who = who " (module not loaded/built in: left to modprobe)"
            close(f)
        }
        else if (hasval) who = "unknown to this script: kernel option, or env of init"
        else who = "unknown to this script: kernel option, or argument of init"
        printf "  %-34s %s\n", w, who
    }
}'
