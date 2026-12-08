#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part IX (first half) examples: build in the container, run in the VM.
#   cd R && tar c lab examples/90-netdev | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/90-netdev/run.sh' > results/90-netdev.txt 2>&1
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd)
E=/work/examples/90-netdev
if [ "$R/examples/90-netdev" != $E ]; then	# the image's workdir is /work
	mkdir -p /work/examples
	rm -rf $E && cp -r "$R/examples/90-netdev" $E
fi
echo "\$ uname -r (container build tree: /opt/linux)"
make -s -C /opt/linux kernelversion
for m in vnic skbdemo skbtx arptap netnotify; do
	echo "\$ make -C $m   (W=1)"
	make -C $E/$m 2>&1 | grep -E 'warning|error|CC|LD' | sed 's|/work/examples/90-netdev/||'
done
echo "\$ make -C user"
make -C $E/user 2>&1 | grep -E 'cc|warning|error'
cd "$R"
VM_CPUS=${VM_CPUS:-2} VM_MEM=${VM_MEM:-1G} lab/vm.sh sh $E/inner.sh
