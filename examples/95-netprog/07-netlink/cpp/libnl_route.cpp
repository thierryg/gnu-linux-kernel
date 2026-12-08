// SPDX-License-Identifier: BSD-3-Clause
// libnl_route.cpp - rtnetlink through libnl-route-3, from C++.
//   libnl_route show | addaddr IFNAME ADDR/LEN
// libnl is the higher-level library (NetworkManager, iw, hostapd): it keeps
// caches of kernel objects (links, addresses, routes, qdiscs...) filled by
// dumps and kept up to date by notifications, with getters and setters per
// attribute. Its objects are reference-counted C structures; unique_ptr with
// the matching *_put/*_free function as deleter makes them RAII.
// Build: g++ libnl_route.cpp $(pkg-config --cflags --libs libnl-route-3.0)
#include <netlink/netlink.h>
#include <netlink/route/addr.h>
#include <netlink/route/link.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <net/if.h>

template <typename T, void (*F)(T *)> struct Deleter {
    void operator()(T *p) const { F(p); }
};
using Sock = std::unique_ptr<nl_sock, Deleter<nl_sock, nl_socket_free>>;
using Cache = std::unique_ptr<nl_cache, Deleter<nl_cache, nl_cache_free>>;
using Addr = std::unique_ptr<rtnl_addr, Deleter<rtnl_addr, rtnl_addr_put>>;
using NlAddr = std::unique_ptr<nl_addr, Deleter<nl_addr, nl_addr_put>>;

static void show(nl_sock *sk)
{
    nl_cache *raw = nullptr;
    if (rtnl_link_alloc_cache(sk, AF_UNSPEC, &raw) < 0) // RTM_GETLINK dump
        return;
    Cache links(raw);
    for (nl_object *o = nl_cache_get_first(links.get()); o; o = nl_cache_get_next(o)) {
        auto *l = reinterpret_cast<rtnl_link *>(o);
        std::printf("libnl link %d: %s mtu %u %s\n", rtnl_link_get_ifindex(l),
                    rtnl_link_get_name(l), rtnl_link_get_mtu(l),
                    (rtnl_link_get_flags(l) & IFF_UP) ? "UP" : "DOWN");
    }
    if (rtnl_addr_alloc_cache(sk, &raw) < 0) // RTM_GETADDR dump
        return;
    Cache addrs(raw);
    for (nl_object *o = nl_cache_get_first(addrs.get()); o; o = nl_cache_get_next(o)) {
        auto *a = reinterpret_cast<rtnl_addr *>(o);
        char s[64], name[IF_NAMESIZE] = "?";
        rtnl_link_i2name(links.get(), rtnl_addr_get_ifindex(a), name, sizeof(name));
        std::printf("libnl addr %s: %s\n", name,
                    nl_addr2str(rtnl_addr_get_local(a), s, sizeof(s)));
    }
}

static int addaddr(nl_sock *sk, const char *ifname, const char *cidr)
{
    nl_addr *raw = nullptr;
    if (int e = nl_addr_parse(cidr, AF_INET, &raw); e < 0) {
        std::printf("libnl: %s: %s\n", cidr, nl_geterror(e));
        return 1;
    }
    NlAddr local(raw);
    Addr a(rtnl_addr_alloc());
    rtnl_addr_set_ifindex(a.get(), static_cast<int>(if_nametoindex(ifname)));
    rtnl_addr_set_local(a.get(), local.get()); // takes its own reference
    int e = rtnl_addr_add(sk, a.get(), NLM_F_EXCL); // waits for the ACK
    std::printf("libnl RTM_NEWADDR %s on %s: %s\n", cidr, ifname,
                e < 0 ? nl_geterror(e) : "ACK");
    return e < 0;
}

int main(int argc, char **argv)
{
    Sock sk(nl_socket_alloc());
    if (!sk || nl_connect(sk.get(), NETLINK_ROUTE) < 0) {
        std::fprintf(stderr, "libnl: cannot open a netlink socket\n");
        return 1;
    }
    if (argc == 2 && std::strcmp(argv[1], "show") == 0) {
        show(sk.get());
        return 0;
    }
    if (argc == 4 && std::strcmp(argv[1], "addaddr") == 0)
        return addaddr(sk.get(), argv[2], argv[3]);
    std::fprintf(stderr, "usage: libnl_route show | addaddr IFNAME ADDR/LEN\n");
    return 2;
}
