#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - build every example of Part IX (second half) in the lab container,
# then run each demo script in its own VM boot (lab/vm.sh, kernel 7.3.8).
#   cd R && tar c lab examples/91-netstack | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/91-netstack/run.sh' > results/91-netstack.txt 2>&1
set -eu
D=$(cd "$(dirname "$0")" && pwd)
KDIR=${KDIR:-/opt/linux}
export KDIR
B=$D/bin
mkdir -p "$B"

echo "=== build: kernel modules (W=1)"
make -s -C "$D/nf_stats" KDIR="$KDIR" 2>&1
make -s -C "$D/nf_xconnect" KDIR="$KDIR" 2>&1
ls "$D"/nf_stats/*.ko "$D"/nf_xconnect/*.ko | sed "s|$D/||"

echo "=== build: in-tree modules missing from the lab config"
cp "$KDIR/net/netfilter/nfnetlink_queue.c" "$KDIR/net/netfilter/nft_queue.c" \
   "$KDIR/net/netfilter/nf_log_syslog.c" "$KDIR/net/netfilter/nfnetlink_hook.c" \
   "$KDIR/net/ipv4/inet_diag.c" \
   "$KDIR/net/ipv4/tcp_diag.c" "$KDIR/net/ipv4/udp_diag.c" \
   "$KDIR/net/unix/diag.c" "$D/intree/"
make -s -C "$D/intree" KDIR="$KDIR" 2>&1
ls "$D"/intree/*.ko | sed "s|$D/||"

echo "=== build: user-space programs (gcc -Wall -Wextra)"
for p in sockaddr_info tcp_echo_epoll tcp_client udp_mmsg unix_fdpass raw_ping \
	 cbpf_filter nl_dump nfq_verdict wg_setup; do
	gcc -O2 -Wall -Wextra -o "$B/$p" "$D/user/$p.c"
	echo "bin/$p"
done
cp "$D/user/ra_send.py" "$B/"

echo "=== build: BPF programs (clang -target bpf)"
# shellcheck disable=SC2043  # one program today; the loop takes more
for p in xdp_count; do
	clang -O2 -g -Wall -target bpf -I/usr/include/x86_64-linux-gnu \
		-c "$D/bpf/$p.bpf.c" -o "$B/$p.bpf.o"
	echo "bin/$p.bpf.o"
done

for s in ${SCRIPTS:-nf-hooks nf-xconnect nft-router iptables-compare nfqueue \
	routing resolver sockets admin-tools sysctl-report netem ipv6-demo \
	xdp overlays}; do
	echo
	echo "=================================================================="
	echo "=== $s.sh"
	echo "=================================================================="
	VM_CPUS=${VM_CPUS:-2} VM_MEM=${VM_MEM:-1G} \
		timeout 300 "$D/../../lab/vm.sh" sh "$D/scripts/in-vm.sh" "$s" 2>&1 || echo "[VM exit status $?]"
done
