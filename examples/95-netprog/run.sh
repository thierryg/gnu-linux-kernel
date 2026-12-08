#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part X: build every example (C, C++, Go, Rust, Python) in the lab
# container, then run each topic script in its own VM boot (lab/vm.sh).
#   cd R && tar c lab examples/95-netprog | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/95-netprog/run.sh' > results/95-netprog.txt 2>&1
#   TOPICS="t01-echo t03-udp" sh run.sh    runs a subset
set -eu
D=$(cd "$(dirname "$0")" && pwd)
cd "$D"

echo "=== toolchains"
gcc --version | head -1
g++ --version | head -1
go version
rustc --version
cargo --version
/usr/bin/python3 --version
/usr/bin/python3 -c 'import scapy, pyroute2; print("scapy", scapy.VERSION, "pyroute2",
	pyroute2.__version__)'

echo "=== build (make): every compiler warning would appear below"
make -s all 2>&1
echo "=== binaries"
(cd bin && find . -type f | sort | tr '\n' ' ' && echo)

for t in ${TOPICS:-t01-echo t02-concurrent t03-udp t04-unix t05-sockopt t06-raw \
	t07-netlink t08-zerocopy t09-perf t10-pitfalls}; do
	echo
	echo "=================================================================="
	echo "=== $t.sh"
	echo "=================================================================="
	cpus=${VM_CPUS:-2}
	[ "$t" = t09-perf ] && cpus=${PERF_CPUS:-3}	# server CPU + 2 loadgen CPUs
	VM_CPUS=$cpus VM_MEM=${VM_MEM:-1G} timeout 400 "$D/../../lab/vm.sh" \
		sh "$D/scripts/in-vm.sh" "$t" 2>&1 || echo "[VM exit status $?]"
done
