#!/bin/sh
# shellcheck disable=SC2046  # directory lists are split on purpose
# subsys-size.sh - the kernel subsystems of KDT2010 slide 94, measured in a
# source tree: lines of code (.c .h .S .rs) and number of system calls each
# one defines (SYSCALL_DEFINEn). Build products are skipped (files newer than
# the top Makefile).
# usage: subsys-size.sh [KSRC]
# SPDX-License-Identifier: BSD-3-Clause
set -eu
K=${1:-/opt/linux}
cd "$K"

# row LABEL PATH... : lines and syscalls of the code files under PATHs
row() {
    label=$1; shift
    find "$@" -type f \( -name '*.[chS]' -o -name '*.rs' \) ! -newer Makefile \
        > /tmp/subsys.$$
    lines=$(xargs cat < /tmp/subsys.$$ | wc -l)
    nsys=$(xargs grep -ho '^SYSCALL_DEFINE[0-6]([a-z0-9_]*' < /tmp/subsys.$$ \
        | sort -u | wc -l)
    printf '%-34s %9d %6d\n' "$label" "$lines" "$nsys"
}

printf '%-34s %9s %6s\n' "subsystem (directories)" "lines" "sysc."
row "syscall entry (x86, kernel/entry)" arch/x86/entry kernel/entry
row "process mgmt (kernel/ w/o sched)" $(find kernel -mindepth 1 -maxdepth 1 \
    ! -name sched ! -name bpf ! -name trace)
row "scheduler (kernel/sched)" kernel/sched
row "memory management (mm)" mm
row "VFS core (fs/*.c)" $(find fs -maxdepth 1 -name '*.[ch]')
row "file systems (fs/*/)" $(find fs -mindepth 1 -maxdepth 1 -type d)
row "block layer (block)" block
row "io_uring" io_uring
row "network stack (net)" net
row "IPC (ipc)" ipc
row "security (security, kernel/bpf)" security kernel/bpf
row "tracing (kernel/trace)" kernel/trace
row "x86 architecture (arch/x86)" arch/x86
row "drivers (drivers, sound)" drivers sound
rm -f /tmp/subsys.$$
echo "(distinct SYSCALL_DEFINEn names; COMPAT_SYSCALL_DEFINE variants not counted)"
