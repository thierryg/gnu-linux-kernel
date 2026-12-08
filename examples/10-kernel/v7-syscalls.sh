#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# v7-syscalls.sh - compare the system calls of Seventh Edition Unix (1979, as
# listed by the KDT2010 training) with the x86-64 system call table of a
# kernel tree.
#
#   sh v7-syscalls.sh [KSRC]        (default: /opt/linux)
set -eu
src=${1:-/opt/linux}
tbl=$src/arch/x86/entry/syscalls/syscall_64.tbl

# V7 system calls (exec* = execl, execv, execle, execve: one kernel entry, exece)
v7="_exit access acct alarm brk chdir chmod chown chroot close creat dup dup2
exece exit fork fstat ftime getegid geteuid getgid getpid getuid gtty indir
ioctl kill link lock lseek mknod mount mpxcall nice open pause phys pipe
pkoff pkon profil ptrace read sbrk setgid setuid signal stat stime stty sync
tell time times umask umount unlink wait write"

# names of the native (common + 64) entries
names=$(awk '!/^#/ && NF && $2 != "x32" { print $3 }' "$tbl")
echo "Table: ${tbl#"$src"/}"
echo "  native entries (common + 64): $(echo "$names" | wc -l)," \
     "x32-only entries: $(awk '!/^#/ && NF && $2 == "x32"' "$tbl" | wc -l)"
echo "  highest native number: $(awk '!/^#/ && NF && $2 != "x32" { n = $1; l = $3 }
    END { print n " (" l ")" }' "$tbl")"
echo

same=""; moved=""; gone=""
for s in $v7; do
    if echo "$names" | grep -qx "$s"; then same="$same $s"; continue; fi
    # usual Linux successor of a V7 call
    case $s in
    _exit|exit) alt=exit_group ;;   exece)  alt=execve ;;
    sbrk)       alt=brk ;;          wait)   alt=wait4 ;;
    signal)     alt=rt_sigaction ;; stime)  alt=settimeofday ;;
    ftime)      alt=gettimeofday ;; umount) alt=umount2 ;;
    tell)       alt=lseek ;;        gtty|stty) alt=ioctl ;;
    nice)       alt=setpriority ;;  lock)   alt=mlock ;;
    *)          alt= ;;
    esac
    if [ -n "$alt" ] && echo "$names" | grep -qx "$alt"; then
        moved="$moved $s->$alt"
    else
        gone="$gone $s"
    fi
done
n() { echo $# ; }
echo "V7 calls present under the same name ($(n $same)):"
echo "$same" | fold -s -w 78 | sed 's/^ */  /; s/ *$//'
echo "V7 calls replaced by a successor ($(n $moved)):"
echo "$moved" | fold -s -w 78 | sed 's/^ */  /; s/ *$//'
echo "V7 calls with no x86-64 entry ($(n $gone)):"
echo "$gone" | fold -s -w 78 | sed 's/^ */  /; s/ *$//'
