/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * netutil.h - tiny helpers shared by the C and C++ examples of Part X.
 * Header-only (static inline) so that every program stays one gcc command.
 * The programs define _GNU_SOURCE before including it (accept4, recvmmsg...).
 */
#ifndef NETUTIL_H
#define NETUTIL_H

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* big enough for any sa_str() result, including a 108-byte sun_path */
#define SA_STRLEN 128

/* print "what: strerror(errno)" and exit(1) */
static inline void die(const char *what)
{
	fprintf(stderr, "%s: %s\n", what, strerror(errno));
	exit(1);
}

/* format any socket address as "addr:port", "[v6]:port" or "unix:path" */
static inline const char *sa_str(const struct sockaddr *sa, char *buf, size_t len)
{
	char ip[INET6_ADDRSTRLEN];

	switch (sa->sa_family) {
	case AF_INET: {
		const struct sockaddr_in *s = (const struct sockaddr_in *)sa;

		inet_ntop(AF_INET, &s->sin_addr, ip, sizeof(ip));
		snprintf(buf, len, "%s:%u", ip, ntohs(s->sin_port));
		break;
	}
	case AF_INET6: {
		const struct sockaddr_in6 *s = (const struct sockaddr_in6 *)sa;

		inet_ntop(AF_INET6, &s->sin6_addr, ip, sizeof(ip));
		snprintf(buf, len, "[%s]:%u", ip, ntohs(s->sin6_port));
		break;
	}
	case AF_UNIX: {
		const struct sockaddr_un *s = (const struct sockaddr_un *)sa;

		if (s->sun_path[0])
			snprintf(buf, len, "unix:%.108s", s->sun_path);
		else
			snprintf(buf, len, "unix:@%.107s", s->sun_path + 1);
		break;
	}
	default:
		snprintf(buf, len, "family %d", sa->sa_family);
	}
	return buf;
}

/* write all of buf, looping over short writes and EINTR */
static inline int write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;

	while (len > 0) {
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

#endif /* NETUTIL_H */
