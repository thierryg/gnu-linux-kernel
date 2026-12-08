// SPDX-License-Identifier: BSD-3-Clause
/*
 * nfq_verdict.c - user-space verdicts with NFQUEUE, over raw nfnetlink
 * (what libnetfilter_queue wraps). Bind to queue QNUM, receive each queued
 * packet, and send NF_DROP if its UDP payload starts with "drop", NF_ACCEPT
 * otherwise. Stops after COUNT packets.
 *   nfq_verdict QNUM COUNT
 */
#include <arpa/inet.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <linux/netfilter.h>
#include <linux/netfilter/nfnetlink.h>
#include <linux/netfilter/nfnetlink_queue.h>
#include "nlhelp.h"

static int fd;
static unsigned short qnum;

static void nfq_msg(struct nlbuf *b, int type, int family)
{
	struct nfgenmsg *g;

	nl_init(b, (NFNL_SUBSYS_QUEUE << 8) | type, NLM_F_ACK, sizeof(*g));
	g = nl_hdr(b);
	g->nfgen_family = family;
	g->version = NFNETLINK_V0;
	g->res_id = htons(qnum);
}

static void config(void)
{
	struct nfqnl_msg_config_cmd cmd = { .command = NFQNL_CFG_CMD_BIND };
	struct nfqnl_msg_config_params params = {
		.copy_range = htonl(0xffff), .copy_mode = NFQNL_COPY_PACKET };
	struct nlbuf b;
	int err;

	nfq_msg(&b, NFQNL_MSG_CONFIG, AF_UNSPEC);
	nl_put(&b, NFQA_CFG_CMD, &cmd, sizeof(cmd));
	nl_send(fd, &b);
	err = nl_recv_all(fd, NULL, NULL);
	nfq_msg(&b, NFQNL_MSG_CONFIG, AF_UNSPEC);
	nl_put(&b, NFQA_CFG_PARAMS, &params, sizeof(params));
	nl_send(fd, &b);
	if (err || (err = nl_recv_all(fd, NULL, NULL))) {
		fprintf(stderr, "bind queue %u: %s\n", qnum, strerror(-err));
		exit(1);
	}
}

static void verdict(unsigned int id, unsigned int v)
{
	struct nfqnl_msg_verdict_hdr vh = { .verdict = htonl(v), .id = htonl(id) };
	struct nlbuf b;

	nfq_msg(&b, NFQNL_MSG_VERDICT, AF_UNSPEC);
	b.nlh.nlmsg_flags = NLM_F_REQUEST;	/* no ACK needed */
	nl_put(&b, NFQA_VERDICT_HDR, &vh, sizeof(vh));
	nl_send(fd, &b);
}

int main(int argc, char **argv)
{
	int count = argc > 2 ? atoi(argv[2]) : 4;
	static char buf[65536 + 4096];

	qnum = argc > 1 ? atoi(argv[1]) : 0;
	fd = nl_open(NETLINK_NETFILTER);
	config();
	printf("nfq: bound to queue %u\n", qnum);
	fflush(stdout);

	while (count > 0) {
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		struct nlmsghdr *h;

		if (n <= 0)
			break;
		for (h = (struct nlmsghdr *)buf; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
			struct nlattr *tb[NFQA_MAX + 1];
			struct nfqnl_msg_packet_hdr *ph;
			const struct iphdr *ip;
			const char *data = "";
			char src[INET_ADDRSTRLEN], text[16];
			int i, plen = 0;
			unsigned int id, v = NF_ACCEPT;

			if (NFNL_MSG_TYPE(h->nlmsg_type) != NFQNL_MSG_PACKET)
				continue;
			nl_parse(tb, NFQA_MAX, (char *)NLMSG_DATA(h) +
				 NLMSG_ALIGN(sizeof(struct nfgenmsg)),
				 h->nlmsg_len - NLMSG_LENGTH(NLMSG_ALIGN(sizeof(struct nfgenmsg))));
			if (!tb[NFQA_PACKET_HDR] || !tb[NFQA_PAYLOAD])
				continue;
			ph = NLA_DATA(tb[NFQA_PACKET_HDR]);
			id = ntohl(ph->packet_id);
			ip = NLA_DATA(tb[NFQA_PAYLOAD]);	/* starts at the IP header */
			if (ip->protocol == IPPROTO_UDP) {
				const struct udphdr *uh = (const void *)((const char *)ip +
									 ip->ihl * 4);

				data = (const char *)(uh + 1);
				plen = ntohs(uh->len) - sizeof(*uh);
			}
			for (i = 0; i < plen && i < (int)sizeof(text) - 1; i++)
				text[i] = data[i] >= 0x20 && data[i] < 0x7f ? data[i] : '.';
			text[i] = '\0';
			if (plen >= 4 && !strncmp(data, "drop", 4))
				v = NF_DROP;
			inet_ntop(AF_INET, &ip->saddr, src, sizeof(src));
			printf("nfq: packet id %u hook %u from %s, %d bytes, payload "
			       "\"%s\" -> %s\n", id, ph->hook, src,
			       NLA_LEN(tb[NFQA_PAYLOAD]), text,
			       v == NF_DROP ? "NF_DROP" : "NF_ACCEPT");
			fflush(stdout);
			verdict(id, v);
			count--;
		}
	}
	return 0;
}
