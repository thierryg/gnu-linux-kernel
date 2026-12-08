#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# dropwatch.sh - count packet drops by reason with the skb:kfree_skb
#                tracepoint (kfree_skb_reason() fires it; consume_skb() does
#                not), while provoking a few typical drops. Needs the
#                topology "topo.sh up vnic-root" (vnic0 in the root netns,
#                vnic1 10.9.0.2 in ns2) and the module directory as $1.
#
#   dropwatch.sh EXAMPLES_DIR
set -eu
D=$1
T=/sys/kernel/tracing
[ -d $T/events ] || mount -t tracefs nodev $T

# The drops we provoke, all towards ns2:
#  - UDP to a port with no socket                -> NO_SOCKET
#  - TCP SYN to a port filtered by nftables      -> NETFILTER_DROP
#  - hand-made UDP frame with a bad checksum     -> UDP_CSUM
#  - skbdemo: kfree_skb_reason() + queue purge   -> PKT_TOO_SMALL, QUEUE_PURGE
ip netns exec ns2 nft -f - <<'EOF'
table inet drop_demo {
	chain input {
		type filter hook input priority 0;
		tcp dport 8080 drop
	}
}
EOF
MAC=$(ip netns exec ns2 cat /sys/class/net/vnic1/address)
# skbdemo stays loaded until the reports are printed: a drop location in
# an unloaded module (or in its freed __init code) can no longer be
# symbolized; ksym() would show whatever symbol precedes the address.
cat > /tmp/dropgen.sh <<EOF
rmmod skbdemo 2>/dev/null
echo x | socat - UDP:10.9.0.2:9999 2>/dev/null
nc -z -w 1 10.9.0.2 8080 || true
insmod $D/skbtx/skbtx.ko ifname=vnic0 dmac=$MAC dport=5555 count=2 bad_csum=1
rmmod skbtx
insmod $D/skbdemo/skbdemo.ko
sleep 0.2
EOF

echo "== tracepoint format (7.3) =="
sed -n '/^format:/,/^print fmt/p' $T/events/skb/kfree_skb/format |
	grep -E 'field:' | sed 's/^[[:space:]]*//; s/;[[:space:]]*offset.*//'

echo "== bpftrace: drops by reason and by function =="
bpftrace -q -e '
tracepoint:skb:kfree_skb {
	@by_reason[args.reason] = count();
	@by_location[ksym(args.location), args.reason] = count();
}' -c "sh /tmp/dropgen.sh"

echo "== tracefs: the same event, reason printed by the kernel =="
echo 1 > $T/tracing_on
echo 1 > $T/events/skb/kfree_skb/enable
echo > $T/trace
sh /tmp/dropgen.sh > /dev/null 2>&1
echo 0 > $T/events/skb/kfree_skb/enable
grep -o 'kfree_skb:.*' $T/trace |
	sed -E 's/skbaddr=[0-9a-fx]+ //; s/rx_sk=[0-9a-fx]+ //' |
	sort | uniq -c | sort -rn
rmmod skbdemo
ip netns exec ns2 nft delete table inet drop_demo
rm -f /tmp/dropgen.sh
