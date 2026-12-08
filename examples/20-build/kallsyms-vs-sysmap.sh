#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kallsyms-vs-sysmap.sh KDIR - compare the link-time addresses of System.map
# with the run-time addresses of /proc/kallsyms: with KASLR every symbol is
# shifted by the same random offset. Also check /proc/config.gz.
set -eu
k=$1
echo "$ cat /proc/sys/kernel/kptr_restrict; grep -o 'nokaslr' /proc/cmdline || echo \
'KASLR on'"
cat /proc/sys/kernel/kptr_restrict
grep -o 'nokaslr' /proc/cmdline || echo 'KASLR on'
printf '%-14s %-18s %-18s %s\n' SYMBOL System.map /proc/kallsyms OFFSET
for s in _text start_kernel _printk cmdline_proc_show _etext; do
	a=$(awk -v s="$s" '$3 == s {print $1; exit}' "$k/System.map")
	b=$(awk -v s="$s" '$3 == s {print $1; exit}' /proc/kallsyms)
	[ -n "$a" ] && [ -n "$b" ] || { echo "$s: not found"; continue; }
	off=$(python3 -c "print(hex(0x$b - 0x$a))")
	printf '%-14s %-18s %-18s %s\n' "$s" "$a" "$b" "$off"
done
echo "$ wc -l System.map /proc/kallsyms"
wc -l < "$k/System.map"; wc -l < /proc/kallsyms
echo "$ grep -c '\[' /proc/kallsyms   (symbols of loaded modules)"
grep -c '\[' /proc/kallsyms || true
echo "$ zcat /proc/config.gz | cmp - $k/.config && echo identical"
zcat /proc/config.gz | cmp - "$k/.config" && echo identical
echo "$ ls -l /sys/kernel/btf/vmlinux; modprobe kheaders; ls -l \
/sys/kernel/kheaders.tar.xz"
ls -l /sys/kernel/btf/vmlinux | awk '{print $5, $9}'
modprobe kheaders && ls -l /sys/kernel/kheaders.tar.xz | awk '{print $5, $9}'
rmmod kheaders
