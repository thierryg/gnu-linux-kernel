#!/bin/sh
# kmode-info.sh - how this machine separates user mode from kernel mode:
# CPU protection features, page-table isolation, CFI/IBT, KASLR, and what
# an unprivileged reader of /proc/kallsyms sees.
# usage: kmode-info.sh   (run as root; uses setpriv to drop privileges)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
echo "== CPU features (/proc/cpuinfo flags) =="
for f in smep smap umip pti pcid la57 ibt user_shstk fred; do
    if grep -qw "$f" /proc/cpuinfo; then s=yes; else s=no; fi
    printf '  %-10s %s\n' "$f" "$s"
done
echo
echo "== vulnerabilities that drive the entry code =="
for v in meltdown spectre_v1 spectre_v2; do
    printf '  %-11s %s\n' "$v" "$(cat /sys/devices/system/cpu/vulnerabilities/$v)"
done
echo
echo "== kernel configuration (/proc/config.gz) =="
opts='MITIGATION_PAGE_TABLE_ISOLATION|X86_KERNEL_IBT|CFI|CFI_CLANG|RANDOMIZE_BASE'
opts="$opts|RANDOMIZE_MEMORY|RANDOMIZE_KSTACK_OFFSET|STRICT_KERNEL_RWX|X86_FRED"
opts="$opts|HARDENED_USERCOPY|SECCOMP_FILTER|BPF_LSM|SECURITY_LANDLOCK"
zcat /proc/config.gz | grep -E "^CONFIG_($opts)=" \
    | sed 's/^/  /'
echo
echo "== the entry symbols (root view of /proc/kallsyms) =="
syms='entry_SYSCALL_64|entry_SYSCALL_64_after_hwframe|do_syscall_64|x64_sys_call'
syms="$syms|sys_call_table|__x64_sys_getppid|asm_exc_page_fault"
syms="$syms|__start_rodata|__end_rodata"
grep -E " ($syms)\$" \
    /proc/kallsyms | sort | sed 's/^/  /'
echo "  (T/t = text, D = data; sys_call_table sits between __start_rodata and"
echo "   __end_rodata: mapped read-only by CONFIG_STRICT_KERNEL_RWX after boot)"
echo
echo "== the same file read by an unprivileged user" \
     "(kptr_restrict=$(cat /proc/sys/kernel/kptr_restrict)) =="
setpriv --reuid=65534 --regid=65534 --clear-groups \
    grep -E ' (do_syscall_64|sys_call_table)$' /proc/kallsyms | sed 's/^/  /'
