// SPDX-License-Identifier: BSD-3-Clause
/*
 * wg_setup.c - configure a WireGuard interface over generic netlink, the
 * interface wg(8) uses (the lab image has no wireguard-tools).
 *   wg_setup set IFNAME PRIVHEX PORT PEERPUBHEX PEERIP PEERPORT ALLOWED/CIDR
 *   wg_setup show IFNAME
 * Keys are 32-byte Curve25519 keys in hex (made with openssl, see the script).
 */
#include <time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <linux/genetlink.h>
#include <linux/time_types.h>
#include <linux/wireguard.h>
#include "nlhelp.h"

static int fd;

static int genl_id;

static void family_cb(struct nlmsghdr *h, void *arg)
{
	struct nlattr *tb[CTRL_ATTR_MAX + 1];
	(void)arg;

	nl_parse(tb, CTRL_ATTR_MAX, (char *)NLMSG_DATA(h) + GENL_HDRLEN,
		 h->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN));
	if (tb[CTRL_ATTR_FAMILY_ID])
		genl_id = *(unsigned short *)NLA_DATA(tb[CTRL_ATTR_FAMILY_ID]);
}

/* generic netlink: ask the "nlctrl" family for the id of family NAME */
static int family_id(const char *name)
{
	struct nlbuf b;
	struct genlmsghdr *g;

	nl_init(&b, GENL_ID_CTRL, 0, GENL_HDRLEN);
	g = nl_hdr(&b);
	g->cmd = CTRL_CMD_GETFAMILY;
	g->version = 1;
	nl_put(&b, CTRL_ATTR_FAMILY_NAME, name, strlen(name) + 1);
	nl_send(fd, &b);
	if (nl_recv_all(fd, family_cb, NULL) || !genl_id) {
		fprintf(stderr, "generic netlink family %s not found\n", name);
		exit(1);
	}
	return genl_id;
}

static void hex2key(const char *hex, unsigned char *key)
{
	int i;

	for (i = 0; i < WG_KEY_LEN; i++)
		sscanf(hex + 2 * i, "%2hhx", &key[i]);
}

static void show_cb(struct nlmsghdr *h, void *arg)
{
	struct nlattr *tb[WGDEVICE_A_MAX + 1], *p;
	unsigned char *k;
	int rem;
	(void)arg;

	nl_parse(tb, WGDEVICE_A_MAX, (char *)NLMSG_DATA(h) + GENL_HDRLEN,
		 h->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN));
	if (tb[WGDEVICE_A_PUBLIC_KEY]) {
		k = NLA_DATA(tb[WGDEVICE_A_PUBLIC_KEY]);
		printf("interface %s: public key %02x%02x%02x%02x..., listening port %u\n",
		       (char *)NLA_DATA(tb[WGDEVICE_A_IFNAME]), k[0], k[1], k[2], k[3],
		       *(unsigned short *)NLA_DATA(tb[WGDEVICE_A_LISTEN_PORT]));
	}
	if (!tb[WGDEVICE_A_PEERS])
		return;
	p = NLA_DATA(tb[WGDEVICE_A_PEERS]);
	rem = NLA_LEN(tb[WGDEVICE_A_PEERS]);
	while (rem >= NLA_HDRLEN) {	/* each peer is a nested attribute */
		struct nlattr *pt[WGPEER_A_MAX + 1];
		struct sockaddr_in *ep;
		struct __kernel_timespec *hs;
		char ip[INET_ADDRSTRLEN] = "?";

		nl_parse(pt, WGPEER_A_MAX, NLA_DATA(p), NLA_LEN(p));
		k = NLA_DATA(pt[WGPEER_A_PUBLIC_KEY]);
		ep = pt[WGPEER_A_ENDPOINT] ? NLA_DATA(pt[WGPEER_A_ENDPOINT]) : NULL;
		if (ep)
			inet_ntop(AF_INET, &ep->sin_addr, ip, sizeof(ip));
		hs = NLA_DATA(pt[WGPEER_A_LAST_HANDSHAKE_TIME]);
		printf("  peer %02x%02x%02x%02x...: endpoint %s:%u, handshake %s, "
		       "rx %llu bytes, tx %llu bytes\n", k[0], k[1], k[2], k[3], ip,
		       ep ? ntohs(ep->sin_port) : 0,
		       hs->tv_sec ? "done" : "none",
		       *(unsigned long long *)NLA_DATA(pt[WGPEER_A_RX_BYTES]),
		       *(unsigned long long *)NLA_DATA(pt[WGPEER_A_TX_BYTES]));
		rem -= NLA_ALIGN(p->nla_len);
		p = (struct nlattr *)((char *)p + NLA_ALIGN(p->nla_len));
	}
}

int main(int argc, char **argv)
{
	struct nlbuf b;
	struct genlmsghdr *g;
	int wg, err;

	if (argc < 3)
		return 2;
	fd = nl_open(NETLINK_GENERIC);
	wg = family_id(WG_GENL_NAME);

	if (!strcmp(argv[1], "show")) {
		nl_init(&b, wg, NLM_F_DUMP, GENL_HDRLEN);
		g = nl_hdr(&b);
		g->cmd = WG_CMD_GET_DEVICE;
		g->version = WG_GENL_VERSION;
		nl_put(&b, WGDEVICE_A_IFNAME, argv[2], strlen(argv[2]) + 1);
		nl_send(fd, &b);
		return -nl_recv_all(fd, show_cb, NULL);
	}
	if (!strcmp(argv[1], "set") && argc == 9) {
		unsigned char priv[WG_KEY_LEN], pub[WG_KEY_LEN];
		unsigned short port = atoi(argv[4]);
		struct sockaddr_in ep = { .sin_family = AF_INET,
					  .sin_port = htons(atoi(argv[7])) };
		struct in_addr allowed;
		unsigned short fam = AF_INET;
		unsigned char cidr;
		struct nlattr *peers, *peer, *ips, *ipn;
		char *slash = strchr(argv[8], '/');

		hex2key(argv[3], priv);
		hex2key(argv[5], pub);
		inet_pton(AF_INET, argv[6], &ep.sin_addr);
		cidr = slash ? atoi(slash + 1) : 32;
		if (slash)
			*slash = '\0';
		inet_pton(AF_INET, argv[8], &allowed);

		nl_init(&b, wg, NLM_F_ACK, GENL_HDRLEN);
		g = nl_hdr(&b);
		g->cmd = WG_CMD_SET_DEVICE;
		g->version = WG_GENL_VERSION;
		nl_put(&b, WGDEVICE_A_IFNAME, argv[2], strlen(argv[2]) + 1);
		nl_put(&b, WGDEVICE_A_PRIVATE_KEY, priv, WG_KEY_LEN);
		nl_put(&b, WGDEVICE_A_LISTEN_PORT, &port, sizeof(port));
		peers = nl_nest_start(&b, WGDEVICE_A_PEERS);
		peer = nl_nest_start(&b, 0);
		nl_put(&b, WGPEER_A_PUBLIC_KEY, pub, WG_KEY_LEN);
		nl_put(&b, WGPEER_A_ENDPOINT, &ep, sizeof(ep));
		ips = nl_nest_start(&b, WGPEER_A_ALLOWEDIPS);
		ipn = nl_nest_start(&b, 0);
		nl_put(&b, WGALLOWEDIP_A_FAMILY, &fam, sizeof(fam));
		nl_put(&b, WGALLOWEDIP_A_IPADDR, &allowed, sizeof(allowed));
		nl_put(&b, WGALLOWEDIP_A_CIDR_MASK, &cidr, sizeof(cidr));
		nl_nest_end(&b, ipn);
		nl_nest_end(&b, ips);
		nl_nest_end(&b, peer);
		nl_nest_end(&b, peers);
		nl_send(fd, &b);
		err = nl_recv_all(fd, NULL, NULL);
		printf("WG_CMD_SET_DEVICE %s: %s\n", argv[2], err ? strerror(-err) : "ok");
		return err ? 1 : 0;
	}
	fprintf(stderr, "usage: see the header of %s\n", __FILE__);
	return 2;
}
