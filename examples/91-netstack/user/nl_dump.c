// SPDX-License-Identifier: BSD-3-Clause
/*
 * nl_dump.c - talk rtnetlink (NETLINK_ROUTE) directly, like ip(8) does:
 *   nl_dump links          RTM_GETLINK dump
 *   nl_dump routes         RTM_GETROUTE dump, IPv4, every table
 *   nl_dump monitor N      join RTNLGRP_LINK + RTNLGRP_IPV4_ROUTE, print N events
 */
#include <net/if.h>
#include <arpa/inet.h>
#include <linux/rtnetlink.h>
#include <linux/if_link.h>
#include "nlhelp.h"

static void print_link(struct nlmsghdr *h, void *arg)
{
	struct ifinfomsg *ifi = NLMSG_DATA(h);
	struct nlattr *tb[IFLA_MAX + 1];
	unsigned char *mac;
	(void)arg;

	nl_parse(tb, IFLA_MAX, IFLA_RTA(ifi), IFLA_PAYLOAD(h));
	printf("%s %2d: %-10s mtu %-5u %s", h->nlmsg_type == RTM_DELLINK ?
	       "DEL" : "   ", ifi->ifi_index,
	       tb[IFLA_IFNAME] ? (char *)NLA_DATA(tb[IFLA_IFNAME]) : "?",
	       tb[IFLA_MTU] ? *(unsigned int *)NLA_DATA(tb[IFLA_MTU]) : 0,
	       ifi->ifi_flags & IFF_UP ? "UP  " : "DOWN");
	if (tb[IFLA_ADDRESS] && NLA_LEN(tb[IFLA_ADDRESS]) == 6) {
		mac = NLA_DATA(tb[IFLA_ADDRESS]);
		printf(" %02x:%02x:%02x:%02x:%02x:%02x",
		       mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
	}
	if (tb[IFLA_LINKINFO]) {	/* nested: IFLA_INFO_KIND = "veth", ... */
		struct nlattr *li[IFLA_INFO_MAX + 1];

		nl_parse(li, IFLA_INFO_MAX, NLA_DATA(tb[IFLA_LINKINFO]),
			 NLA_LEN(tb[IFLA_LINKINFO]));
		if (li[IFLA_INFO_KIND])
			printf(" kind %s", (char *)NLA_DATA(li[IFLA_INFO_KIND]));
	}
	putchar('\n');
}

static const char *rt_proto(int p)
{
	switch (p) {
	case RTPROT_KERNEL: return "kernel";
	case RTPROT_BOOT: return "boot";
	case RTPROT_STATIC: return "static";
	case RTPROT_RA: return "ra";
	case RTPROT_DHCP: return "dhcp";
	default: return "other";
	}
}

static void print_route(struct nlmsghdr *h, void *arg)
{
	struct rtmsg *r = NLMSG_DATA(h);
	struct nlattr *tb[RTA_MAX + 1];
	char dst[INET_ADDRSTRLEN] = "default", gw[INET_ADDRSTRLEN], dev[IF_NAMESIZE];
	unsigned int table;
	(void)arg;

	if (r->rtm_family != AF_INET)
		return;
	nl_parse(tb, RTA_MAX, RTM_RTA(r), RTM_PAYLOAD(h));
	table = tb[RTA_TABLE] ? *(unsigned int *)NLA_DATA(tb[RTA_TABLE]) : r->rtm_table;
	if (tb[RTA_DST])
		inet_ntop(AF_INET, NLA_DATA(tb[RTA_DST]), dst, sizeof(dst));
	printf("%s table %-5u %s/%u", h->nlmsg_type == RTM_DELROUTE ? "DEL" : "   ",
	       table, dst, r->rtm_dst_len);
	if (tb[RTA_GATEWAY])
		printf(" via %s", inet_ntop(AF_INET, NLA_DATA(tb[RTA_GATEWAY]),
					    gw, sizeof(gw)));
	if (tb[RTA_OIF])
		printf(" dev %s", if_indextoname(*(int *)NLA_DATA(tb[RTA_OIF]), dev)
		       ? dev : "?");
	if (tb[RTA_MULTIPATH]) {	/* ECMP: a list of struct rtnexthop */
		struct rtnexthop *nh = NLA_DATA(tb[RTA_MULTIPATH]);
		int len = NLA_LEN(tb[RTA_MULTIPATH]);

		while (len >= (int)sizeof(*nh)) {
			struct nlattr *nt[RTA_MAX + 1];

			nl_parse(nt, RTA_MAX, RTNH_DATA(nh), nh->rtnh_len - sizeof(*nh));
			printf(" nexthop");
			if (nt[RTA_GATEWAY])
				printf(" via %s", inet_ntop(AF_INET, NLA_DATA(nt[RTA_GATEWAY]),
							    gw, sizeof(gw)));
			printf(" weight %d", nh->rtnh_hops + 1);
			len -= RTNH_ALIGN(nh->rtnh_len);
			nh = RTNH_NEXT(nh);
		}
	}
	printf(" proto %s scope %u type %u", rt_proto(r->rtm_protocol),
	       r->rtm_scope, r->rtm_type);
	if (tb[RTA_PRIORITY])
		printf(" metric %u", *(unsigned int *)NLA_DATA(tb[RTA_PRIORITY]));
	putchar('\n');
}

static void print_event(struct nlmsghdr *h, void *arg)
{
	if (h->nlmsg_type == RTM_NEWLINK || h->nlmsg_type == RTM_DELLINK)
		print_link(h, arg);
	else if (h->nlmsg_type == RTM_NEWROUTE || h->nlmsg_type == RTM_DELROUTE)
		print_route(h, arg);
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "links";
	struct nlbuf b;
	int fd = nl_open(NETLINK_ROUTE);

	if (!strcmp(what, "links")) {
		nl_init(&b, RTM_GETLINK, NLM_F_DUMP, sizeof(struct ifinfomsg));
		nl_send(fd, &b);
		return -nl_recv_all(fd, print_link, NULL);
	}
	if (!strcmp(what, "routes")) {
		struct rtmsg *r;

		nl_init(&b, RTM_GETROUTE, NLM_F_DUMP, sizeof(*r));
		r = nl_hdr(&b);
		r->rtm_family = AF_INET;
		nl_send(fd, &b);
		return -nl_recv_all(fd, print_route, NULL);
	}
	if (!strcmp(what, "monitor")) {
		int groups[] = { RTNLGRP_LINK, RTNLGRP_IPV4_ROUTE }, i, n;

		n = argc > 2 ? atoi(argv[2]) : 1;
		for (i = 0; i < 2; i++)
			setsockopt(fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP,
				   &groups[i], sizeof(groups[i]));
		printf("monitor: waiting for %d events\n", n);
		fflush(stdout);
		while (n-- > 0) {
			static char buf[16384];
			ssize_t len = recv(fd, buf, sizeof(buf), 0);
			struct nlmsghdr *h;

			for (h = (struct nlmsghdr *)buf; NLMSG_OK(h, len);
			     h = NLMSG_NEXT(h, len))
				print_event(h, NULL);
			fflush(stdout);
		}
		return 0;
	}
	fprintf(stderr, "usage: %s links|routes|monitor N\n", argv[0]);
	return 2;
}
