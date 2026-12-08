/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * nlhelp.h - a few lines of raw netlink plumbing shared by nl_dump.c,
 * nfq_verdict.c and wg_setup.c (libmnl's job, without the library).
 */
#ifndef NLHELP_H
#define NLHELP_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <linux/netlink.h>
#include <sys/socket.h>

struct nlbuf {
	union {
		struct nlmsghdr nlh;
		char raw[8192];
	};
};

static inline void nl_init(struct nlbuf *b, unsigned short type,
			   unsigned short flags, size_t hdrlen)
{
	memset(b, 0, sizeof(*b));
	b->nlh.nlmsg_len = NLMSG_LENGTH(hdrlen);
	b->nlh.nlmsg_type = type;
	b->nlh.nlmsg_flags = NLM_F_REQUEST | flags;
	b->nlh.nlmsg_seq = 1;
}

/* family header right after the nlmsghdr */
static inline void *nl_hdr(struct nlbuf *b)
{
	return NLMSG_DATA(&b->nlh);
}

static inline struct nlattr *nl_put(struct nlbuf *b, unsigned short type,
				    const void *data, size_t len)
{
	struct nlattr *a = (struct nlattr *)(b->raw + NLMSG_ALIGN(b->nlh.nlmsg_len));

	a->nla_type = type;
	a->nla_len = NLA_HDRLEN + len;
	if (len)
		memcpy((char *)a + NLA_HDRLEN, data, len);
	b->nlh.nlmsg_len = NLMSG_ALIGN(b->nlh.nlmsg_len) + NLA_ALIGN(a->nla_len);
	return a;
}

static inline struct nlattr *nl_nest_start(struct nlbuf *b, unsigned short type)
{
	return nl_put(b, type | NLA_F_NESTED, NULL, 0);
}

static inline void nl_nest_end(struct nlbuf *b, struct nlattr *nest)
{
	nest->nla_len = b->raw + b->nlh.nlmsg_len - (char *)nest;
}

/* walk attributes: tb[type] = attribute, for type <= max */
static inline void nl_parse(struct nlattr **tb, int max, void *start, int len)
{
	struct nlattr *a = start;

	memset(tb, 0, sizeof(*tb) * (max + 1));
	while (len >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN && a->nla_len <= len) {
		int t = a->nla_type & NLA_TYPE_MASK;

		if (t <= max)
			tb[t] = a;
		len -= NLA_ALIGN(a->nla_len);
		a = (struct nlattr *)((char *)a + NLA_ALIGN(a->nla_len));
	}
}

#define NLA_DATA(a) ((void *)((char *)(a) + NLA_HDRLEN))
#define NLA_LEN(a) ((a)->nla_len - NLA_HDRLEN)

static inline int nl_open(int proto)
{
	struct sockaddr_nl sa = { .nl_family = AF_NETLINK };
	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, proto);

	if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("netlink socket");
		exit(1);
	}
	return fd;
}

static inline void nl_send(int fd, struct nlbuf *b)
{
	struct sockaddr_nl k = { .nl_family = AF_NETLINK }; /* pid 0: kernel */

	if (sendto(fd, b->raw, b->nlh.nlmsg_len, 0, (struct sockaddr *)&k,
		   sizeof(k)) < 0) {
		perror("netlink sendto");
		exit(1);
	}
}

/* Receive until NLMSG_DONE (dump) or an ACK/error; call cb for each message.
 * Returns 0 or -errno from an NLMSG_ERROR. */
static inline int nl_recv_all(int fd, void (*cb)(struct nlmsghdr *, void *),
			      void *arg)
{
	static char buf[65536];

	for (;;) {
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		struct nlmsghdr *h;

		if (n < 0)
			return -errno;
		for (h = (struct nlmsghdr *)buf; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
			if (h->nlmsg_type == NLMSG_DONE)
				return 0;
			if (h->nlmsg_type == NLMSG_ERROR) {
				struct nlmsgerr *e = NLMSG_DATA(h);

				return e->error;	/* 0 = ACK */
			}
			if (cb)
				cb(h, arg);
			if (!(h->nlmsg_flags & NLM_F_MULTI))
				return 0;
		}
	}
}
#endif
