#!/bin/sh
# crashdump.sh - (container side) take a memory dump of the running VM from
# QEMU (dump-guest-memory, through "vng --dump") and analyze the ELF
# vmcore offline with drgn: the hypervisor's equivalent of kdump.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
KDIR=${KDIR:-/opt/linux}
DRGN=$(command -v drgn || echo /opt/venv/bin/drgn)
rm -f /work/dump.ready /work/dump.done /work/vmcore.elf
cat > /work/dump-guest.sh <<EOS
insmod $D/memdebug_demo/memdebug_demo.ko
echo "keep 25" > /sys/kernel/debug/memdebug_demo/cmd
sleep 120 &
echo \$! > /work/dump.pid
touch /work/dump.ready
i=0; while [ ! -e /work/dump.done ] && [ \$i -lt 600 ]; do sleep 0.1; i=\$((i+1)); done
EOS
vng --run "$KDIR" --debug --cpus "${VM_CPUS:-2}" --memory 512M --rwdir /work \
	--user root --exec "sh /work/dump-guest.sh" > /dev/null 2>&1 &
vm=$!
i=0; while [ ! -e /work/dump.ready ] && [ $i -lt 200 ]; do sleep 0.3; i=$((i + 1)); done
echo "\$ vng --dump /work/vmcore.elf"
vng --dump /work/vmcore.elf
touch /work/dump.done
wait $vm || true
echo "\$ file vmcore.elf; size"
file /work/vmcore.elf | cut -d, -f1-2; du -m /work/vmcore.elf | cut -f1
echo "\$ drgn -c vmcore.elf -s vmlinux -s memdebug_demo.ko drgn_demo.py PID"
"$DRGN" -c /work/vmcore.elf -s "$KDIR/vmlinux" -s "$D/memdebug_demo/memdebug_demo.ko" \
	"$D/debug/drgn_demo.py" "$(cat /work/dump.pid)" 2>&1
rm -f /work/vmcore.elf
