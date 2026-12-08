// SPDX-License-Identifier: BSD-3-Clause
/*
 * udp.c - UDP in C: echo server, connected client, multicast, broadcast.
 *   udp server PORT N                  echo N datagrams back to their sender
 *   udp client HOST PORT MSG           connect()ed UDP socket: send, wait 1 s
 *   udp mrecv GROUP PORT IFADDR N      join GROUP on the interface of IFADDR
 *   udp msend GROUP PORT IFADDR MSG    send one datagram to GROUP (TTL 1)
 *   udp bsend BCAST PORT MSG [noopt]   broadcast (noopt: without SO_BROADCAST)
 * Receivers give up after 5 s without traffic (SO_RCVTIMEO).
 */
#define _GNU_SOURCE
#include <net/if.h>
#include <sys/time.h>
#include "../../common/netutil.h"

static int udp_socket(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	struct timeval tv = { .tv_sec = 5 };

	if (fd < 0)
		die("socket");
	if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)))
		die("SO_RCVTIMEO");
	return fd;
}

static struct sockaddr_in addr(const char *ip, const char *port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };

	if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) {
		fprintf(stderr, "bad address %s\n", ip);
		exit(2);
	}
	return a;
}

/* receive and print N datagrams; echo them back if echo is set */
static int receive(int fd, long n, int echo)
{
	char buf[2048], from[SA_STRLEN];

	for (long i = 0; i < n; i++) {
		struct sockaddr_storage peer;
		socklen_t plen = sizeof(peer);
		ssize_t r = recvfrom(fd, buf, sizeof(buf) - 1, 0,
				     (struct sockaddr *)&peer, &plen);

		if (r < 0) {
			perror("recvfrom");	/* EAGAIN after the 5 s timeout */
			return 1;
		}
		buf[r] = '\0';
		printf("c: %zd bytes from %s: %s\n", r,
		       sa_str((struct sockaddr *)&peer, from, sizeof(from)), buf);
		fflush(stdout);
		if (echo && sendto(fd, buf, (size_t)r, 0,
				   (struct sockaddr *)&peer, plen) < 0)
			perror("sendto");
	}
	return 0;
}

static int server(const char *port, long n)
{
	struct sockaddr_in a = addr("0.0.0.0", port);
	int fd = udp_socket();

	if (bind(fd, (struct sockaddr *)&a, sizeof(a)))
		die("bind");
	printf("c: udp server on 0.0.0.0:%s\n", port);
	fflush(stdout);
	return receive(fd, n, 1);
}

static int client(const char *host, const char *port, const char *msg)
{
	struct sockaddr_in a = addr(host, port);
	struct timeval tv = { .tv_sec = 1 };
	int fd = udp_socket();
	char buf[2048];
	ssize_t r;

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	/* connect() on UDP: fixes the peer, filters what we receive, and lets
	 * ICMP errors (port unreachable) come back as ECONNREFUSED */
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)))
		die("connect");
	if (send(fd, msg, strlen(msg), 0) < 0)
		die("send");
	r = recv(fd, buf, sizeof(buf) - 1, 0);
	if (r < 0) {
		printf("c client: recv: %s\n", strerror(errno));
		return 1;
	}
	buf[r] = '\0';
	printf("c client: reply \"%s\" from %s:%s\n", buf, host, port);
	return 0;
}

static int mrecv(const char *group, const char *port, const char *ifaddr, long n)
{
	struct sockaddr_in a = addr("0.0.0.0", port);	/* bind the port, any address */
	struct ip_mreqn mr = { .imr_multiaddr = addr(group, port).sin_addr,
			       .imr_address = addr(ifaddr, port).sin_addr };
	int one = 1, fd = udp_socket();

	/* several receivers of the same group on one host need SO_REUSEADDR */
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)))
		die("bind");
	/* IGMP join: the kernel sends a membership report on that interface */
	if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr)))
		die("IP_ADD_MEMBERSHIP");
	printf("c: joined %s on %s, port %s\n", group, ifaddr, port);
	fflush(stdout);
	return receive(fd, n, 0);
}

static int msend(const char *group, const char *port, const char *ifaddr,
		 const char *msg)
{
	struct sockaddr_in g = addr(group, port);
	struct in_addr ifa = addr(ifaddr, port).sin_addr;
	unsigned char ttl = 1, loop = 0;
	int fd = udp_socket();

	setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));	/* egress */
	setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
	setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
	if (sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&g, sizeof(g)) < 0)
		die("sendto");
	printf("c: sent \"%s\" to %s:%s via %s\n", msg, group, port, ifaddr);
	return 0;
}

static int bsend(const char *bcast, const char *port, const char *msg, int opt)
{
	struct sockaddr_in b = addr(bcast, port);
	int fd = udp_socket();

	if (opt && setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt)))
		die("SO_BROADCAST");
	if (sendto(fd, msg, strlen(msg), 0, (struct sockaddr *)&b, sizeof(b)) < 0) {
		printf("c: sendto %s %s SO_BROADCAST: %s\n", bcast,
		       opt ? "with" : "without", strerror(errno));
		return 1;
	}
	printf("c: broadcast \"%s\" to %s:%s\n", msg, bcast, port);
	return 0;
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";

	if (!strcmp(cmd, "server") && argc == 4)
		return server(argv[2], atol(argv[3]));
	if (!strcmp(cmd, "client") && argc == 5)
		return client(argv[2], argv[3], argv[4]);
	if (!strcmp(cmd, "mrecv") && argc == 6)
		return mrecv(argv[2], argv[3], argv[4], atol(argv[5]));
	if (!strcmp(cmd, "msend") && argc == 6)
		return msend(argv[2], argv[3], argv[4], argv[5]);
	if (!strcmp(cmd, "bsend") && (argc == 5 || argc == 6))
		return bsend(argv[2], argv[3], argv[4], argc == 5);
	fprintf(stderr, "usage: see the comment at the top of udp.c\n");
	return 2;
}
