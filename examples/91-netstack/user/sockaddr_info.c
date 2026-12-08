// SPDX-License-Identifier: BSD-3-Clause
/*
 * sockaddr_info.c - the socket address formats of 7.3 user space, and what
 * getaddrinfo() returns for a name (the modern replacement of the 2007
 * gethostbyname()/inet_addr()/inet_ntoa() trio).
 *   sockaddr_info [NAME [SERVICE]]
 */
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <linux/if_packet.h>
#include <linux/netlink.h>

#define SHOW(type, fam, addrfield) \
	printf("%-23s %4zu  %-10s %s at offset %zu\n", #type, sizeof(type), \
	       fam, #addrfield, offsetof(type, addrfield))

int main(int argc, char **argv)
{
	const char *name = argc > 1 ? argv[1] : "localhost";
	const char *serv = argc > 2 ? argv[2] : "http";
	struct addrinfo hints = { .ai_family = AF_UNSPEC,
				  .ai_socktype = SOCK_STREAM,
				  .ai_flags = AI_ADDRCONFIG };
	struct addrinfo *res, *ai;
	struct in_addr a4;
	char buf[INET6_ADDRSTRLEN];
	int err;

	printf("%-23s %4s  %-10s %s\n", "structure", "size", "family", "address field");
	SHOW(struct sockaddr, "generic", sa_data);
	SHOW(struct sockaddr_in, "AF_INET", sin_addr);
	SHOW(struct sockaddr_in6, "AF_INET6", sin6_addr);
	SHOW(struct sockaddr_un, "AF_UNIX", sun_path);
	SHOW(struct sockaddr_ll, "AF_PACKET", sll_addr);
	SHOW(struct sockaddr_nl, "AF_NETLINK", nl_pid);
	SHOW(struct sockaddr_storage, "any", ss_family);

	/* inet_pton()/inet_ntop() replace inet_addr()/inet_ntoa() */
	inet_pton(AF_INET, "192.168.1.1", &a4);
	printf("\ninet_pton(\"192.168.1.1\") = 0x%08x (network order), "
	       "ntohl() = 0x%08x\n", a4.s_addr, ntohl(a4.s_addr));

	err = getaddrinfo(name, serv, &hints, &res);
	if (err) {
		printf("getaddrinfo(%s): %s\n", name, gai_strerror(err));
		return 1;
	}
	printf("\ngetaddrinfo(\"%s\", \"%s\"):\n", name, serv);
	for (ai = res; ai; ai = ai->ai_next) {
		const void *addr;
		unsigned int port;

		if (ai->ai_family == AF_INET6) {
			struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)ai->ai_addr;

			addr = &s6->sin6_addr;
			port = ntohs(s6->sin6_port);
		} else {
			struct sockaddr_in *s4 = (struct sockaddr_in *)ai->ai_addr;

			addr = &s4->sin_addr;
			port = ntohs(s4->sin_port);
		}
		inet_ntop(ai->ai_family, addr, buf, sizeof(buf));
		printf("  %-8s %-26s port %u, addrlen %u\n",
		       ai->ai_family == AF_INET6 ? "AF_INET6" : "AF_INET",
		       buf, port, ai->ai_addrlen);
	}
	freeaddrinfo(res);
	return 0;
}
