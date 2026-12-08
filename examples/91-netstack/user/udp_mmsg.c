// SPDX-License-Identifier: BSD-3-Clause
/*
 * udp_mmsg.c - batch UDP I/O: sendmmsg(2) sends N datagrams with one system
 * call, recvmmsg(2) receives up to BATCH datagrams per call.
 *   udp_mmsg recv PORT TOTAL     udp_mmsg send HOST PORT TOTAL
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#define BATCH 8

int main(int argc, char **argv)
{
	struct mmsghdr msgs[BATCH];
	struct iovec iov[BATCH];
	char bufs[BATCH][64];
	struct sockaddr_in sa = { .sin_family = AF_INET };
	int fd, i, total, done = 0, calls = 0;

	if (argc < 4)
		return 2;
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	memset(msgs, 0, sizeof(msgs));
	for (i = 0; i < BATCH; i++) {
		iov[i].iov_base = bufs[i];
		iov[i].iov_len = sizeof(bufs[i]);
		msgs[i].msg_hdr.msg_iov = &iov[i];
		msgs[i].msg_hdr.msg_iovlen = 1;
	}
	if (!strcmp(argv[1], "recv")) {
		struct timespec to = { .tv_sec = 5 };

		sa.sin_port = htons(atoi(argv[2]));
		total = atoi(argv[3]);
		if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
			perror("bind");
			return 1;
		}
		printf("recv: bound to UDP port %s\n", argv[2]);
		fflush(stdout);
		while (done < total) {
			/* MSG_WAITFORONE: block for the first, then take what is queued */
			int n = recvmmsg(fd, msgs, BATCH, MSG_WAITFORONE, &to);

			if (n <= 0)
				break;
			calls++;
			done += n;
			printf("recv: recvmmsg() call %d returned %d datagrams "
			       "(first: \"%.*s\")\n", calls, n,
			       (int)msgs[0].msg_len, bufs[0]);
		}
	} else {
		inet_pton(AF_INET, argv[2], &sa.sin_addr);
		sa.sin_port = htons(atoi(argv[3]));
		total = atoi(argv[4]);
		connect(fd, (struct sockaddr *)&sa, sizeof(sa));
		while (done < total) {
			int n = total - done < BATCH ? total - done : BATCH;

			for (i = 0; i < n; i++)
				iov[i].iov_len = snprintf(bufs[i], sizeof(bufs[i]),
							  "datagram %d", done + i);
			n = sendmmsg(fd, msgs, n, 0);
			if (n <= 0) {
				perror("sendmmsg");
				return 1;
			}
			calls++;
			done += n;
		}
		printf("send: %d datagrams in %d sendmmsg() calls\n", done, calls);
	}
	close(fd);
	return 0;
}
