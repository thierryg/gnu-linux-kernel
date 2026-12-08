#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# vm-tests.sh - runs as root inside the virtme-ng guest (lab/vm.sh): loads,
# exercises and unloads every module built by run.sh.
set -u
EX=$(cd "$(dirname "$0")" && pwd)
S=$EX/scripts
KV=$(uname -r)
say() { printf '\n######## %s\n' "$*"; }
run() { echo "\$ $*"; "$@"; }
try() { echo "\$ $*"; "$@" 2>&1 || echo "(exit status $?)"; }
# shell command line given as one string (redirections), /bin/echo reports
# the real errno of a failed write(2) where the dash builtin says "I/O error"
sh_run() { echo "\$ $1"; sh -c "$1" 2>&1 || echo "(exit status $?)"; }
mark=$(dmesg | wc -l)
klog() {	# kernel messages since the last call
	echo "\$ dmesg -t   (new lines)"
	dmesg -t | tail -n +$((mark + 1))
	mark=$(dmesg | wc -l)
}

say "Inside the virtme-ng guest"
run uname -r
run cat /proc/cmdline
echo "\$ cat /proc/1/comm"; cat /proc/1/comm
echo "\$ findmnt -n -o TARGET,FSTYPE,SOURCE / ; findmnt for /work /etc /lib/modules"
findmnt -n -o TARGET,FSTYPE,SOURCE /
findmnt -n -o TARGET,FSTYPE,SOURCE /work
findmnt -n -o TARGET,FSTYPE,SOURCE /etc
findmnt -n -o TARGET,FSTYPE,SOURCE /usr/lib/modules
run ls -l /lib/modules
run cat /proc/sys/kernel/tainted

say "hello: insmod, lsmod, rmmod, and the system calls behind them"
cd "$EX/hello"
echo "\$ strace -e trace=finit_module,init_module,delete_module insmod hello.ko"
strace -e trace=finit_module,init_module,delete_module insmod hello.ko 2>&1
echo "\$ lsmod | grep -E '^(Module|hello)'"; lsmod | grep -E '^(Module|hello)'
echo "\$ grep '^hello ' /proc/modules"; grep '^hello ' /proc/modules
run sh "$S/modinspect.sh" hello hello.ko
run cat /proc/sys/kernel/tainted
echo "\$ strace -e trace=delete_module rmmod hello"
strace -e trace=delete_module rmmod hello 2>&1
klog
try rmmod hello

say "params: every parameter type"
cd "$EX/params"
echo "\$ modinfo -p params.ko"; modinfo -p params.ko
run insmod params.ko whom=universe howmany=2 nums=1,2,3 tag=abc p_invbool=1 \
	p_hex=0x1234 rate=250 debug_level=3 secret=7
klog
run sh "$S/modinspect.sh" params params.ko
sh_run '/bin/echo 5000 > /sys/module/params/parameters/rate'
sh_run '/bin/echo 500 > /sys/module/params/parameters/rate'
run cat /sys/module/params/parameters/rate
sh_run '/bin/echo maybe > /sys/module/params/parameters/p_bool'
sh_run '/bin/echo n > /sys/module/params/parameters/p_bool'
run cat /sys/module/params/parameters/p_bool
sh_run '/bin/echo 1 > /sys/module/params/parameters/p_invbool'
run rmmod params
klog
try insmod params.ko tag=muchtoolong
try insmod params.ko nums=1,2,3,4,5
try insmod params.ko howmany=two
run insmod params.ko bogus=1 howmany=0
run rmmod params
klog
echo "# built-in code has /sys/module/<name>/parameters too:"
echo "\$ grep . /sys/module/printk/parameters/*"; grep . /sys/module/printk/parameters/*

say "usage: the module reference count"
cd "$EX/usage"
run insmod usage.ko
run cat /sys/module/usage/refcnt
run cat /dev/kdt_usage
echo "\$ exec 3</dev/kdt_usage    # keep the device open"
exec 3</dev/kdt_usage
run cat /sys/module/usage/refcnt
echo "\$ lsmod | grep usage"; lsmod | grep '^usage'
try rmmod usage
echo "\$ exec 3<&-"; exec 3<&-
run cat /sys/module/usage/refcnt
sh_run '/bin/echo 1 > /sys/module/usage/parameters/pin'
run cat /sys/module/usage/refcnt
try rmmod usage
sh_run '/bin/echo 0 > /sys/module/usage/parameters/pin'
run rmmod usage
klog

say "export: symbols, namespaces, dependencies"
cd "$EX/export"
try insmod consumer/kdt_consumer.ko
klog
run insmod provider/kdt_provider.ko
run insmod consumer/kdt_consumer.ko
klog
echo "\$ lsmod | grep kdt_"; lsmod | grep kdt_
run ls /sys/module/kdt_provider/holders
run cat /sys/module/kdt_provider/refcnt
echo "\$ grep -w -E 'kdt_(hello|add|calls)' /proc/kallsyms"
grep -w -E 'kdt_(hello|add|calls)' /proc/kallsyms | sed 's/^[0-9a-f]* /<addr> /'
echo "\$ grep -E '__ksymtab_kdt|__kstrtab_kdt|__kstrtabns_kdt' /proc/kallsyms | wc -l"
grep -c -E '__ksymtab_kdt|__kstrtab_kdt' /proc/kallsyms || true
try rmmod kdt_provider
run rmmod kdt_consumer
run rmmod kdt_provider
klog

say "depmod and modprobe"
X=/lib/modules/$KV/extra
run mkdir -p "$X"
run cp provider/kdt_provider.ko consumer/kdt_consumer.ko ../params/params.ko \
	../hello/hello.ko ../platform/kdt_sensor_drv.ko ../platform/kdt_sensor_dev.ko "$X/"
run depmod -a
echo "\$ grep -E '^extra/' /lib/modules/$KV/modules.dep"
grep -E '^extra/' "/lib/modules/$KV/modules.dep"
echo "\$ grep kdt /lib/modules/$KV/modules.alias"
grep kdt "/lib/modules/$KV/modules.alias"
echo "\$ grep -E 'kdt_(hello|add|calls)' /lib/modules/$KV/modules.symbols"
grep -E 'kdt_(hello|add|calls)' "/lib/modules/$KV/modules.symbols"
echo "\$ ls /lib/modules/$KV/ | grep modules"; ls "/lib/modules/$KV/" | grep modules
run modprobe --show-depends kdt_consumer
run modprobe -v kdt_consumer
echo "\$ lsmod | grep kdt_"; lsmod | grep kdt_
run modprobe -r -v kdt_consumer
echo "\$ lsmod | grep -c kdt_"; lsmod | grep -c kdt_ || true
run sh "$S/moddeps.sh" kdt_provider
run sh "$S/moddeps.sh" nft_masq
run sh "$S/moddeps.sh" -d nft_masq
klog

say "modprobe.d: options, alias, softdep, blacklist"
cat > /etc/modprobe.d/kdt.conf <<'CONF'
# /etc/modprobe.d/kdt.conf - read by modprobe (kmod), never by insmod
options params whom=modprobe.d howmany=2
alias kdt-greeter params
softdep kdt_consumer pre: params
blacklist hello
CONF
run cat /etc/modprobe.d/kdt.conf
echo "\$ modprobe -c | grep -E 'kdt|params|hello'"
modprobe -c | grep -E 'kdt|params|hello$'
run modprobe -n -v kdt_consumer
run modprobe kdt-greeter
klog
run modprobe -r params
run modprobe -n -v hello
try modprobe -b -v hello
echo "\$ lsmod | grep -c '^hello '"; lsmod | grep -c '^hello ' || true
run modprobe -v hello
run modprobe -r hello
rm /etc/modprobe.d/kdt.conf
klog

say "platform driver + platform devices, uevents and autoloading"
cd "$EX/platform"
run insmod "$X/kdt_sensor_dev.ko"
run udevadm settle
echo "\$ lsmod | grep kdt_sensor"; lsmod | grep kdt_sensor
klog
run cat /sys/bus/platform/devices/kdt-sensor.0/modalias
run ls /sys/bus/platform/drivers/kdt_sensor
run sh "$S/sysfs-walk.sh" /sys/bus/platform/devices/kdt-sensor.0
run sh "$S/sysfs-walk.sh" /sys/bus/platform/devices/kdt-sensor.1
D=/sys/bus/platform/devices/kdt-sensor.0
echo "\$ for i in \$(seq 13); do printf '%s / ' \"\$(cat \$D/value)\"; done   # D=$D"
for i in $(seq 13); do printf '%s / ' "$(cat $D/value)"; done; echo
sh_run "/bin/echo 150 > $D/threshold"
sh_run "/bin/echo 30 > $D/threshold"
echo "\$ for i in \$(seq 5); do printf '%s / ' \"\$(cat \$D/value)\"; done"
for i in $(seq 5); do printf '%s / ' "$(cat $D/value)"; done; echo
sh_run "/bin/echo 1 > $D/value"
echo "\$ grep kdt /proc/iomem"; grep kdt /proc/iomem
echo "\$ ls -l /sys/devices/platform/kdt-sensor.0/ | awk '{ print \$1, \$9, \$10, \$11 }'"
ls -l /sys/devices/platform/kdt-sensor.0/ | awk '{ print $1, $9, $10, $11 }'
sh_run '/bin/echo kdt-sensor.1 > /sys/bus/platform/drivers/kdt_sensor/unbind'
run ls /sys/bus/platform/drivers/kdt_sensor
sh_run '/bin/echo kdt-sensor.1 > /sys/bus/platform/drivers/kdt_sensor/bind'
run cat /sys/bus/platform/devices/kdt-sensor.1/label
klog
run rmmod kdt_sensor_dev
run rmmod kdt_sensor_drv
klog
run cat /proc/sys/kernel/tainted

say "endianness and portability"
cd "$EX/endian"
run insmod kdt_endian.ko dyndbg=+p
run rmmod kdt_endian
klog
run "$EX/user/endian_user"

say "scope-based cleanup vs goto"
cd "$EX/cleanup"
run insmod cleanup_demo.ko
run rmmod cleanup_demo
klog

say "the same misc driver in C and in Rust"
run insmod "$EX/cmisc/kdt_cmisc.ko"
run insmod "$EX/rust_misc/kdt_rust_misc.ko"
echo "\$ ls -l /dev/kdt-*"; ls -l /dev/kdt-* | awk '{ print $1, $5, $6, $10 }'
run "$EX/user/misc_test"
klog
echo "\$ lsmod | grep -E 'kdt_(cmisc|rust_misc)'"; lsmod | grep -E 'kdt_(cmisc|rust_misc)'
run rmmod kdt_cmisc kdt_rust_misc

say "Rust hello with parameters"
cd "$EX/rust_hello"
run modinfo kdt_rust_hello.ko
run insmod kdt_rust_hello.ko howmany=3 loud=1
run ls /sys/module/kdt_rust_hello
try ls /sys/module/kdt_rust_hello/parameters
run rmmod kdt_rust_hello
try insmod kdt_rust_hello.ko howmany=100
klog

say "errno values"
run "$EX/user/errno_table"

say "taint, and a forced unload (CONFIG_MODULE_FORCE_UNLOAD=y)"
run insmod "$EX/hello/hello.ko"
run sh "$S/taint.sh"
cd "$EX/usage"
run insmod usage.ko pin=1
run cat /sys/module/usage/refcnt
try rmmod usage
run rmmod -f usage
klog
run sh "$S/taint.sh"
run rmmod hello

say "kernel log check"
echo "\$ dmesg | grep -E 'WARNING:|BUG:|circular locking|UBSAN:|KFENCE:|Oops' | wc -l"
dmesg | grep -E 'WARNING:|BUG:|circular locking|UBSAN:|KFENCE:|Oops' | wc -l
