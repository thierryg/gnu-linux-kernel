// SPDX-License-Identifier: BSD-3-Clause
/*
 * nl_route.c - rtnetlink with nothing but the socket API and <linux/rtnetlink.h>.
 *   nl_route dump                     links, IPv4/IPv6 addresses, IPv4 routes
 *   nl_route addaddr IFNAME ADDR/LEN  RTM_NEWADDR, checked with an ACK
 *   nl_route monitor N                print N link/address events
 * A request is a struct nlmsghdr, a family header (ifinfomsg, ifaddrmsg,
 * rtmsg) and attributes (struct rtattr: length, type, value, 4-byte
 * aligned). A dump answers with several datagrams of messages ending with
 * NLMSG_DONE; errors and ACKs are NLMSG_ERROR messages (error 0 = ACK).
 */
#define _GNU_SOURCE
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include "../../common/netutil.h"

#ifndef NLMSGERR_ATTR_MSG
#define NLMSGERR_ATTR_MSG 1
#endif

static char buf[32768] __attribute__((aligned(4)));

static int nl_open(unsigned int groups)
{
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK, .nl_groups = groups };
	int one = 1, fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);

	if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof(sa)))
		die("netlink socket");
	/* extended ACK (4.12): errors come with a text message; CAP_ACK: the
	 * error does not echo our whole request back, only its header */
	setsockopt(fd, SOL_NETLINK, NETLINK_EXT_ACK, &one, sizeof(one));
	setsockopt(fd, SOL_NETLINK, NETLINK_CAP_ACK, &one, sizeof(one));
	return fd;
}

/* parse attributes into tb[type] (the kernel's nla_parse, in 6 lines) */
static void parse(struct rtattr *tb[], int max, struct rtattr *rta, int len)
{
	memset(tb, 0, sizeof(*tb) * (size_t)(max + 1));
	for (; RTA_OK(rta, len); rta = RTA_NEXT(rta, len))
		if (rta->rta_type <= max)
			tb[rta->rta_type] = rta;
}

static void show_link(struct nlmsghdr *h)
{
	struct ifinfomsg *ifi = NLMSG_DATA(h);
	struct rtattr *tb[IFLA_MAX + 1];

	parse(tb, IFLA_MAX, IFLA_RTA(ifi), (int)IFLA_PAYLOAD(h));
	printf("%s %d: %s", h->nlmsg_type == RTM_NEWLINK ? "link" : "dellink",
	       ifi->ifi_index, tb[IFLA_IFNAME] ? (char *)RTA_DATA(tb[IFLA_IFNAME]) : "?");
	printf(" mtu %u %s", tb[IFLA_MTU] ? *(unsigned int *)RTA_DATA(tb[IFLA_MTU]) : 0,
	       ifi->ifi_flags & IFF_UP ? "UP" : "DOWN");
	if (tb[IFLA_OPERSTATE])	/* RFC 2863 state: 2 down, 6 up, 0 unknown */
		printf(" oper %u", *(unsigned char *)RTA_DATA(tb[IFLA_OPERSTATE]));
	if (tb[IFLA_ADDRESS] && RTA_PAYLOAD(tb[IFLA_ADDRESS]) == 6) {
		unsigned char *m = RTA_DATA(tb[IFLA_ADDRESS]);

		printf(" %02x:%02x:%02x:%02x:%02x:%02x",
		       m[0], m[1], m[2], m[3], m[4], m[5]);
	}
	printf("\n");
}

static void show_addr(struct nlmsghdr *h)
{
	struct ifaddrmsg *ifa = NLMSG_DATA(h);
	struct rtattr *tb[IFA_MAX + 1];
	char a[INET6_ADDRSTRLEN], ifn[IF_NAMESIZE] = "?";

	parse(tb, IFA_MAX, IFA_RTA(ifa), (int)IFA_PAYLOAD(h));
	if (!tb[IFA_ADDRESS])
		return;
	inet_ntop(ifa->ifa_family, RTA_DATA(tb[IFA_ADDRESS]), a, sizeof(a));
	if_indextoname(ifa->ifa_index, ifn);
	printf("%s %u (%s): %s/%u scope %u\n",
	       h->nlmsg_type == RTM_NEWADDR ? "addr" : "deladdr",
	       ifa->ifa_index, ifn, a, ifa->ifa_prefixlen, ifa->ifa_scope);
}

static void show_route(struct nlmsghdr *h)
{
	struct rtmsg *r = NLMSG_DATA(h);
	struct rtattr *tb[RTA_MAX + 1];
	char a[INET6_ADDRSTRLEN] = "default", gw[INET6_ADDRSTRLEN] = "";
	char ifn[IF_NAMESIZE] = "?";

	parse(tb, RTA_MAX, RTM_RTA(r), (int)RTM_PAYLOAD(h));
	if (r->rtm_table != RT_TABLE_MAIN)
		return;	/* the local and default tables are dumped too */
	if (tb[RTA_DST])
		inet_ntop(r->rtm_family, RTA_DATA(tb[RTA_DST]), a, sizeof(a));
	if (tb[RTA_GATEWAY])
		inet_ntop(r->rtm_family, RTA_DATA(tb[RTA_GATEWAY]), gw, sizeof(gw));
	if (tb[RTA_OIF])
		if_indextoname(*(unsigned int *)RTA_DATA(tb[RTA_OIF]), ifn);
	printf("route %s/%u%s%s dev %s proto %u\n", a, r->rtm_dst_len,
	       *gw ? " via " : "", gw, ifn, r->rtm_protocol);
}

static void show(struct nlmsghdr *h)
{
	switch (h->nlmsg_type) {
	case RTM_NEWLINK:
	case RTM_DELLINK:
		show_link(h);
		break;
	case RTM_NEWADDR:
	case RTM_DELADDR:
		show_addr(h);
		break;
	case RTM_NEWROUTE:
		show_route(h);
		break;
	}
	fflush(stdout);
}

/* NLMSG_ERROR: error 0 is an ACK; with NETLINK_EXT_ACK, attributes follow
 * the struct nlmsgerr (NLM_F_ACK_TLVS), among them a text message */
static int nl_error(struct nlmsghdr *h)
{
	struct nlmsgerr *e = NLMSG_DATA(h);
	struct rtattr *tb[8] = { 0 };

	if (h->nlmsg_flags & NLM_F_ACK_TLVS)
		parse(tb, 7, (struct rtattr *)(e + 1),
		      (int)(h->nlmsg_len - NLMSG_HDRLEN - sizeof(*e)));
	if (e->error && tb[NLMSGERR_ATTR_MSG])
		printf("kernel says: %s\n", (char *)RTA_DATA(tb[NLMSGERR_ATTR_MSG]));
	return e->error;
}

/* read answers until NLMSG_DONE (dump) or NLMSG_ERROR (ACK); returns -errno */
static int nl_recv(int fd, int max_msgs)
{
	for (;;) {
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		struct nlmsghdr *h = (struct nlmsghdr *)buf;

		if (n < 0)
			die("recv");
		for (; NLMSG_OK(h, (size_t)n); h = NLMSG_NEXT(h, n)) {
			if (h->nlmsg_type == NLMSG_DONE)
				return 0;
			if (h->nlmsg_type == NLMSG_ERROR)
				return nl_error(h);
			show(h);
			if (max_msgs && --max_msgs == 0)
				return 0;
		}
	}
}

static void dump(int fd, int type, int family)
{
	struct {
		struct nlmsghdr h;
		struct rtgenmsg g;	/* the minimal family header of a dump */
	} req = {
		.h = { .nlmsg_len = sizeof(req), .nlmsg_type = (uint16_t)type,
		       .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
		       .nlmsg_seq = (uint32_t)type },
		.g = { .rtgen_family = (unsigned char)family },
	};

	if (send(fd, &req, sizeof(req), 0) < 0)
		die("send");
	nl_recv(fd, 0);
}

static int addaddr(int fd, const char *ifname, const char *cidr)
{
	struct {
		struct nlmsghdr h;
		struct ifaddrmsg ifa;
		char attrs[64];
	} req;
	char ip[64], *slash;
	struct rtattr *rta;
	struct in_addr in;
	int err;

	snprintf(ip, sizeof(ip), "%s", cidr);
	slash = strchr(ip, '/');
	if (slash)
		*slash = '\0';
	if (!slash || inet_pton(AF_INET, ip, &in) != 1) {
		fprintf(stderr, "bad address %s (ADDR/LEN expected)\n", cidr);
		return 2;
	}
	memset(&req, 0, sizeof(req));
	req.h.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifaddrmsg));
	req.h.nlmsg_type = RTM_NEWADDR;
	/* CREATE|EXCL: fail if it exists; ACK: always answer, even on success */
	req.h.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL;
	req.h.nlmsg_seq = 1;
	req.ifa.ifa_family = AF_INET;
	req.ifa.ifa_prefixlen = (unsigned char)atoi(slash + 1);
	req.ifa.ifa_index = if_nametoindex(ifname);
	rta = (struct rtattr *)((char *)&req + NLMSG_ALIGN(req.h.nlmsg_len));
	rta->rta_type = IFA_LOCAL;
	rta->rta_len = RTA_LENGTH(4);
	memcpy(RTA_DATA(rta), &in, 4);
	req.h.nlmsg_len = NLMSG_ALIGN(req.h.nlmsg_len) + RTA_ALIGN(rta->rta_len);
	rta = (struct rtattr *)((char *)&req + req.h.nlmsg_len);
	rta->rta_type = IFA_ADDRESS;
	rta->rta_len = RTA_LENGTH(4);
	memcpy(RTA_DATA(rta), &in, 4);
	req.h.nlmsg_len += RTA_ALIGN(rta->rta_len);
	if (send(fd, &req, req.h.nlmsg_len, 0) < 0)
		die("send");
	err = nl_recv(fd, 0);
	printf("RTM_NEWADDR %s on %s (index %u): %s\n", cidr, ifname, req.ifa.ifa_index,
	       err ? strerror(-err) : "ACK");
	return err ? 1 : 0;
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "dump")) {
		int fd = nl_open(0);

		dump(fd, RTM_GETLINK, AF_UNSPEC);
		dump(fd, RTM_GETADDR, AF_UNSPEC);
		dump(fd, RTM_GETROUTE, AF_INET);
		return 0;
	}
	if (argc == 4 && !strcmp(argv[1], "addaddr"))
		return addaddr(nl_open(0), argv[2], argv[3]);
	if (argc == 3 && !strcmp(argv[1], "monitor")) {
		/* multicast groups as a bitmask in bind(); NETLINK_ADD_MEMBERSHIP
		 * takes RTNLGRP_* numbers and reaches groups above 32 */
		int fd = nl_open(RTMGRP_LINK | RTMGRP_IPV4_IFADDR);

		printf("monitor: waiting for %s events\n", argv[2]);
		fflush(stdout);
		nl_recv(fd, atoi(argv[2]));
		return 0;
	}
	fprintf(stderr, "usage: nl_route dump | addaddr IFNAME ADDR/LEN | monitor N\n");
	return 2;
}
