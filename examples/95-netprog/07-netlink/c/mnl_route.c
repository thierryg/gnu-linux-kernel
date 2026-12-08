// SPDX-License-Identifier: BSD-3-Clause
/*
 * mnl_route.c - the same rtnetlink requests with libmnl (netfilter project).
 *   mnl_route links | addaddr IFNAME ADDR/LEN
 * libmnl is a thin layer: it builds headers and attributes in a caller's
 * buffer (mnl_nlmsg_put_header, mnl_attr_put_*), checks sequence numbers and
 * port IDs, and turns NLMSG_ERROR/NLMSG_DONE into return values
 * (mnl_cb_run). The messages on the wire are byte for byte those of nl_route.c.
 * Build: gcc mnl_route.c -lmnl
 */
#define _GNU_SOURCE
#include <libmnl/libmnl.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <time.h>
#include "../../common/netutil.h"

static int link_attr(const struct nlattr *a, void *data)
{
	const struct nlattr **tb = data;
	int type = mnl_attr_get_type(a);

	if (mnl_attr_type_valid(a, IFLA_MAX) < 0)
		return MNL_CB_OK;	/* newer kernel, unknown attribute: skip */
	if (type == IFLA_IFNAME && mnl_attr_validate(a, MNL_TYPE_STRING) < 0)
		return MNL_CB_ERROR;
	if (type == IFLA_MTU && mnl_attr_validate(a, MNL_TYPE_U32) < 0)
		return MNL_CB_ERROR;
	tb[type] = a;
	return MNL_CB_OK;
}

static int link_cb(const struct nlmsghdr *nlh, void *data)
{
	const struct nlattr *tb[IFLA_MAX + 1] = { 0 };
	struct ifinfomsg *ifm = mnl_nlmsg_get_payload(nlh);

	(void)data;
	mnl_attr_parse(nlh, sizeof(*ifm), link_attr, tb);
	printf("mnl link %d: %s mtu %u %s\n", ifm->ifi_index,
	       tb[IFLA_IFNAME] ? mnl_attr_get_str(tb[IFLA_IFNAME]) : "?",
	       tb[IFLA_MTU] ? mnl_attr_get_u32(tb[IFLA_MTU]) : 0,
	       ifm->ifi_flags & IFF_UP ? "UP" : "DOWN");
	return MNL_CB_OK;
}

int main(int argc, char **argv)
{
	char buf[MNL_SOCKET_BUFFER_SIZE];
	struct mnl_socket *nl;
	struct nlmsghdr *nlh;
	unsigned int seq = (unsigned int)time(NULL), portid;
	int ret;

	if (!(argc == 2 && !strcmp(argv[1], "links")) &&
	    !(argc == 4 && !strcmp(argv[1], "addaddr"))) {
		fprintf(stderr, "usage: mnl_route links | addaddr IFNAME ADDR/LEN\n");
		return 2;
	}
	nl = mnl_socket_open(NETLINK_ROUTE);
	if (!nl || mnl_socket_bind(nl, 0, MNL_SOCKET_AUTOPID) < 0)
		die("mnl_socket");
	portid = mnl_socket_get_portid(nl);

	nlh = mnl_nlmsg_put_header(buf);
	nlh->nlmsg_seq = seq;
	if (argc == 2) {
		struct rtgenmsg *rt;

		nlh->nlmsg_type = RTM_GETLINK;
		nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
		rt = mnl_nlmsg_put_extra_header(nlh, sizeof(*rt));
		rt->rtgen_family = AF_PACKET;
	} else {
		struct ifaddrmsg *ifa;
		struct in_addr in;
		char ip[64], *slash;

		snprintf(ip, sizeof(ip), "%s", argv[3]);
		slash = strchr(ip, '/');
		if (slash)
			*slash = '\0';
		if (!slash || inet_pton(AF_INET, ip, &in) != 1) {
			fprintf(stderr, "bad address %s\n", argv[3]);
			return 2;
		}
		nlh->nlmsg_type = RTM_NEWADDR;
		nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
		ifa = mnl_nlmsg_put_extra_header(nlh, sizeof(*ifa));
		ifa->ifa_family = AF_INET;
		ifa->ifa_prefixlen = (unsigned char)atoi(slash + 1);
		ifa->ifa_index = if_nametoindex(argv[2]);
		mnl_attr_put_u32(nlh, IFA_LOCAL, in.s_addr);
		mnl_attr_put_u32(nlh, IFA_ADDRESS, in.s_addr);
	}
	if (mnl_socket_sendto(nl, nlh, nlh->nlmsg_len) < 0)
		die("mnl_socket_sendto");
	/* run the callback on each message until DONE (dump) or the ACK */
	while ((ret = (int)mnl_socket_recvfrom(nl, buf, sizeof(buf))) > 0) {
		ret = mnl_cb_run(buf, (size_t)ret, seq, portid,
				 argc == 2 ? link_cb : NULL, NULL);
		if (ret <= MNL_CB_STOP)
			break;
	}
	if (argc == 4)
		printf("mnl RTM_NEWADDR %s on %s: %s\n", argv[3], argv[2],
		       ret < 0 ? strerror(errno) : "ACK");
	mnl_socket_close(nl);
	return ret < 0;
}
