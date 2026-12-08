// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkserial_xfer - termios test of a serial link between two ttys.
 *   sdkserial_xfer TTY_A TTY_B BYTES
 * Both ends in raw mode (cfmakeraw: no echo, no CR/LF translation, 8 bits),
 * 115200 baud; sends BYTES of a pattern A->B then B->A, reading on the other
 * end with poll() until everything arrived, and compares. Also prints the
 * modem lines of A (TIOCMGET) before and after clearing DTR (TIOCMBIC).
 */
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

static int open_raw(const char *path)
{
	struct termios t;
	int fd = open(path, O_RDWR | O_NOCTTY);

	if (fd < 0) {
		perror(path);
		exit(1);
	}
	tcgetattr(fd, &t);
	cfmakeraw(&t);
	cfsetspeed(&t, B115200);
	t.c_cflag |= CLOCAL | CREAD;
	if (tcsetattr(fd, TCSANOW, &t)) {
		perror("tcsetattr");
		exit(1);
	}
	tcflush(fd, TCIOFLUSH);
	return fd;
}

static int xfer(int from, int to, size_t n, const char *dir)
{
	unsigned char *out = malloc(n), *in = malloc(n);
	struct pollfd p = { .fd = to, .events = POLLIN };
	size_t sent = 0, got = 0;
	int ok;

	for (size_t i = 0; i < n; i++)
		out[i] = (unsigned char)(i * 13 + 7);
	while (got < n) {
		if (sent < n) {
			ssize_t w = write(from, out + sent,
					  n - sent > 1024 ? 1024 : n - sent);

			if (w < 0) {
				perror("write");
				return 1;
			}
			sent += w;
		}
		if (poll(&p, 1, 2000) <= 0) {
			fprintf(stderr, "%s: timeout after %zu bytes\n", dir, got);
			return 1;
		}
		ssize_t r = read(to, in + got, n - got);

		if (r < 0) {
			perror("read");
			return 1;
		}
		got += r;
	}
	ok = !memcmp(in, out, n);
	printf("%s: %zu bytes %s\n", dir, n, ok ? "ok" : "MISMATCH");
	free(out);
	free(in);
	return !ok;
}

static void show_lines(int fd, const char *when)
{
	int m = 0;

	ioctl(fd, TIOCMGET, &m);
	printf("modem lines %s: DTR=%d RTS=%d CTS=%d DSR=%d CD=%d\n", when,
	       !!(m & TIOCM_DTR), !!(m & TIOCM_RTS), !!(m & TIOCM_CTS),
	       !!(m & TIOCM_DSR), !!(m & TIOCM_CD));
}

int main(int argc, char **argv)
{
	int a, b, ret = 0, dtr = TIOCM_DTR;
	size_t n;

	if (argc < 4) {
		fprintf(stderr, "usage: %s TTY_A TTY_B BYTES\n", argv[0]);
		return 2;
	}
	n = strtoul(argv[3], NULL, 0);
	a = open_raw(argv[1]);
	b = open_raw(argv[2]);
	ret |= xfer(a, b, n, "A->B");
	ret |= xfer(b, a, n, "B->A");
	show_lines(a, "after open");
	ioctl(a, TIOCMBIC, &dtr);
	show_lines(a, "after TIOCMBIC DTR");
	close(a);
	close(b);
	return ret;
}
