// SPDX-License-Identifier: BSD-3-Clause
/*
 * zc.c - four ways to send a file over TCP, and what they cost.
 *   zc sink PORT N                      receive N connections, count bytes
 *   zc send HOST PORT FILE MODE
 *     rw        read() into a buffer, write() it: two copies, 2 syscalls/chunk
 *     sendfile  sendfile(): page cache -> socket inside the kernel (2.2)
 *     splice    file -> pipe -> socket with splice() (2.6.17): the generic form
 *     zerocopy  read() + send(MSG_ZEROCOPY) (4.14): the NIC reads our buffer;
 *               completions arrive on the error queue (MSG_ERRQUEUE), and
 *               SO_EE_CODE_ZEROCOPY_COPIED says the kernel had to copy anyway
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/errqueue.h>
#include <poll.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <time.h>
#include "../../common/netutil.h"

#define CHUNK (256 * 1024)

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int sink(const char *port, int n)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };
	static char buf[1 << 20];
	int one = 1, ls = socket(AF_INET, SOCK_STREAM, 0);

	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(ls, (struct sockaddr *)&a, sizeof(a)) || listen(ls, 16))
		die("bind/listen");
	printf("sink: port %s\n", port);
	fflush(stdout);
	while (n--) {
		int c = accept(ls, NULL, NULL);
		long total = 0;
		ssize_t r;

		while ((r = read(c, buf, sizeof(buf))) > 0)
			total += r;
		printf("sink: received %ld bytes\n", total);
		fflush(stdout);
		close(c);
	}
	return 0;
}

/* drain MSG_ZEROCOPY completions; returns the number of sends completed */
static long zc_completions(int fd, int wait, long *copied)
{
	long done = 0;

	for (;;) {
		char ctl[128];
		struct msghdr m = { .msg_control = ctl, .msg_controllen = sizeof(ctl) };
		struct pollfd p = { .fd = fd, .events = 0 };	/* POLLERR is implicit */
		struct cmsghdr *cm;
		struct sock_extended_err *ee;

		if (recvmsg(fd, &m, MSG_ERRQUEUE | MSG_DONTWAIT) < 0) {
			if (errno == EAGAIN && wait && poll(&p, 1, 1000) > 0)
				continue;
			return done;
		}
		cm = CMSG_FIRSTHDR(&m);
		if (!cm)
			continue;
		ee = (struct sock_extended_err *)CMSG_DATA(cm);
		if (ee->ee_origin != SO_EE_ORIGIN_ZEROCOPY)
			continue;
		/* one notification covers the send() calls ee_info .. ee_data */
		done += ee->ee_data - ee->ee_info + 1;
		if (ee->ee_code & SO_EE_CODE_ZEROCOPY_COPIED)
			*copied += ee->ee_data - ee->ee_info + 1;
		wait = 0;	/* got one: do not block for the next */
	}
}

static int do_send(const char *host, const char *port, const char *file, const char *mode)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };
	static char buf[CHUNK];
	long calls = 0, sends = 0, done = 0, copied = 0, notif = 0;
	off_t off = 0;
	struct stat st;
	double t0;
	int one = 1, s = socket(AF_INET, SOCK_STREAM, 0), f = open(file, O_RDONLY);
	int pfd[2];

	if (s < 0 || f < 0 || fstat(f, &st))
		die("socket/open");
	inet_pton(AF_INET, host, &a.sin_addr);
	if (!strcmp(mode, "zerocopy") &&
	    setsockopt(s, SOL_SOCKET, SO_ZEROCOPY, &one, sizeof(one)))
		die("SO_ZEROCOPY");
	if (connect(s, (struct sockaddr *)&a, sizeof(a)))
		die("connect");
	t0 = now();
	if (!strcmp(mode, "rw")) {
		ssize_t n;

		while ((n = read(f, buf, CHUNK)) > 0) {
			calls++;
			if (write_all(s, buf, (size_t)n))
				die("write");
			calls++;
		}
	} else if (!strcmp(mode, "sendfile")) {
		while (off < st.st_size) {
			ssize_t n = sendfile(s, f, &off, (size_t)(st.st_size - off));

			if (n <= 0)
				die("sendfile");
			calls++;
		}
	} else if (!strcmp(mode, "splice")) {
		if (pipe(pfd))
			die("pipe");
		while (off < st.st_size) {	/* the pipe is the kernel-side buffer */
			ssize_t n = splice(f, &off, pfd[1], NULL, CHUNK, SPLICE_F_MOVE);

			if (n <= 0)
				die("splice in");
			calls++;
			while (n > 0) {
				ssize_t w = splice(pfd[0], NULL, s, NULL, (size_t)n,
						   SPLICE_F_MOVE | SPLICE_F_MORE);

				if (w <= 0)
					die("splice out");
				n -= w;
				calls++;
			}
		}
	} else if (!strcmp(mode, "zerocopy")) {
		ssize_t n;

		/* the buffer may not be reused before its completion arrives:
		 * here we wait for each one (a real sender keeps a pool) */
		while ((n = read(f, buf, CHUNK)) > 0) {
			ssize_t w = send(s, buf, (size_t)n, MSG_ZEROCOPY);

			calls += 2;
			if (w < 0)
				die("send(MSG_ZEROCOPY)");
			if (w < n)	/* rare with a blocking socket; keep it simple */
				write_all(s, buf + w, (size_t)(n - w));
			sends++;
			while (done < sends) {
				long d = zc_completions(s, 1, &copied);

				if (!d)
					break;
				done += d;
				notif++;
			}
		}
	} else {
		fprintf(stderr, "unknown mode %s\n", mode);
		return 2;
	}
	shutdown(s, SHUT_WR);
	if (read(s, buf, 1) < 0)	/* the sink closes: every byte was delivered */
		perror("read");
	printf("send %-8s: %lld bytes, %ld syscalls, %.1f ms", mode,
	       (long long)st.st_size, calls, (now() - t0) * 1e3);
	if (!strcmp(mode, "zerocopy"))
		printf(", %ld zerocopy sends, %ld completed (%ld notifications), "
		       "%ld copied", sends, done, notif, copied);
	printf("\n");
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "sink"))
		return sink(argv[2], atoi(argv[3]));
	if (argc == 6 && !strcmp(argv[1], "send"))
		return do_send(argv[2], argv[3], argv[4], argv[5]);
	fprintf(stderr, "usage: zc sink PORT N | send HOST PORT FILE rw|sendfile|splice|"
		"zerocopy\n");
	return 2;
}
