#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""pyroute2_demo.py - the same rtnetlink work with pyroute2.

    pyroute2_demo.py show | addaddr IFNAME ADDR/LEN | monitor N

pyroute2's IPRoute speaks rtnetlink directly (no "ip" command behind it):
messages are decoded into objects whose attributes are reached with
get("IFLA_IFNAME"); errors come back as NetlinkError(errno, message).
"""
import sys

from pyroute2 import IPRoute
from pyroute2.netlink.exceptions import NetlinkError


def main(a):
    with IPRoute() as ipr:
        if a == ["show"]:
            for link in ipr.get_links():  # RTM_GETLINK dump
                print(f"pyroute2 link {link['index']}: {link.get('IFLA_IFNAME')} "
                      f"mtu {link.get('IFLA_MTU')} {link.get('IFLA_OPERSTATE')}")
            for ad in ipr.get_addr():  # RTM_GETADDR dump
                print(f"pyroute2 addr {ad['index']}: {ad.get('IFA_ADDRESS')}/"
                      f"{ad['prefixlen']}")
            for rt in ipr.get_routes(family=2, table=254):  # main table, IPv4
                dst = rt.get("RTA_DST") or "default"
                via = f" via {rt.get('RTA_GATEWAY')}" if rt.get("RTA_GATEWAY") else ""
                print(f"pyroute2 route {dst}/{rt['dst_len']}{via} "
                      f"oif {rt.get('RTA_OIF')}")
        elif len(a) == 3 and a[0] == "addaddr":
            idx = ipr.link_lookup(ifname=a[1])[0]
            addr, plen = a[2].split("/")
            try:
                ipr.addr("add", index=idx, address=addr, prefixlen=int(plen))
                print(f"pyroute2 RTM_NEWADDR {a[2]} on {a[1]}: ACK")
            except NetlinkError as e:
                print(f"pyroute2 RTM_NEWADDR {a[2]} on {a[1]}: NetlinkError {e.code} "
                      f"({e})")
                sys.exit(1)
        elif len(a) == 2 and a[0] == "monitor":
            ipr.bind()  # subscribe to the default rtnetlink groups
            print(f"pyroute2 monitor: waiting for {a[1]} events", flush=True)
            n = int(a[1])
            while n > 0:
                for msg in ipr.get():
                    name = msg.get("IFLA_IFNAME") or msg.get("IFA_ADDRESS") or ""
                    print(f"pyroute2 event {msg['event']} {name}", flush=True)
                    n -= 1
                    if n == 0:
                        break
        else:
            sys.exit("usage: pyroute2_demo.py show | addaddr IFNAME ADDR/LEN | monitor N")


if __name__ == "__main__":
    main(sys.argv[1:])
