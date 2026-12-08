#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# bpf-env.sh - is this kernel ready for eBPF? Config options, sysctls, file systems,
# BTF, LSM list, JIT. Read-only; run as root for the complete picture.
set -u
cfg() {		# print the value of each CONFIG_ option (from /proc/config.gz)
	for o in "$@"; do
		v=$(zcat /proc/config.gz 2>/dev/null | grep -E "^(# )?CONFIG_${o}[= ]" | head -1)
		case "$v" in
		"# "*) v="not set" ;;
		"") v="(absent)" ;;
		*) v=${v#*=} ;;
		esac
		printf '  %-28s %s\n' "CONFIG_$o" "$v"
	done
}
echo "kernel: $(uname -r)"
echo "core:"
cfg BPF BPF_SYSCALL BPF_JIT BPF_JIT_ALWAYS_ON BPF_JIT_DEFAULT_ON BPF_UNPRIV_DEFAULT_OFF \
    BPF_LSM BPF_EVENTS DEBUG_INFO_BTF DEBUG_INFO_BTF_MODULES BPF_PRELOAD
echo "attach points:"
cfg KPROBES UPROBES FPROBE FUNCTION_TRACER DYNAMIC_FTRACE_WITH_DIRECT_CALLS CGROUP_BPF \
    NET_CLS_BPF NET_ACT_BPF NET_SCH_BPF XDP_SOCKETS NETFILTER_BPF_LINK NETKIT \
    BPF_STREAM_PARSER SCHED_CLASS_EXT HID_BPF FUNCTION_ERROR_INJECTION BPF_KPROBE_OVERRIDE
echo "sysctls:"
for s in kernel/unprivileged_bpf_disabled kernel/bpf_stats_enabled \
	 net/core/bpf_jit_enable net/core/bpf_jit_harden \
	 net/core/bpf_jit_kallsyms net/core/bpf_jit_limit; do
	printf '  %-34s %s\n' "$s" "$(cat /proc/sys/$s 2>/dev/null || echo '(absent)')"
done
echo "file systems:"
grep -E ' (bpf|tracefs|debugfs|cgroup2) ' /proc/mounts |
	awk '{printf "  %-8s on %s\n", $3, $2}'
grep -q ' bpf ' /proc/mounts || echo "  bpffs not mounted (mount -t bpf bpf /sys/fs/bpf)"
echo "BTF:"
ls -l /sys/kernel/btf/vmlinux 2>/dev/null |
	awk '{printf "  /sys/kernel/btf/vmlinux %s bytes\n", $5}'
echo "  modules with BTF: $(ls /sys/kernel/btf | grep -vc '^vmlinux$')"
lsm=$(cat /sys/kernel/security/lsm 2>/dev/null ||
	echo '(no lsm file: CONFIG_SECURITY off)')
printf 'LSM list: %s\n' "$lsm"
n() { bpftool $1 show 2>/dev/null | grep -c '^[0-9]'; }
echo "loaded: $(n prog) programs, $(n map) maps, $(n link) links"
