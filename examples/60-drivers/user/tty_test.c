// SPDX-License-Identifier: BSD-3-Clause
/*
 * tty_test.c - talks across the ttyloop null-modem pair: raw mode transfer,
 * then canonical mode (the n_tty line discipline assembles lines and
 * handles the erase character), then a termios speed change.
 */
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static ssize_t read_timeout(int fd, char *buf, size_t len, int ms)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };

	if (poll(&p, 1, ms) <= 0)
		return 0;
	return read(fd, buf, len);
}

int main(void)
{
	struct termios t;
	char buf[128];
	ssize_t n;
	int a = open("/dev/ttyloop0", O_RDWR | O_NOCTTY);
	int b = open("/dev/ttyloop1", O_RDWR | O_NOCTTY);

	if (a < 0 || b < 0) {
		perror("open");
		return 1;
	}
	/* 1. Raw mode (the driver's default termios): bytes pass unchanged. */
	tcgetattr(b, &t);
	printf("1. default lflag ICANON=%d ECHO=%d, speed %u\n",
	       !!(t.c_lflag & ICANON), !!(t.c_lflag & ECHO),
	       cfgetospeed(&t) == B115200 ? 115200 : 0);
	write(a, "ping\r\n", 6);
	n = read_timeout(b, buf, sizeof(buf), 500);
	printf("   ttyloop1 got %zd bytes: ", n);
	for (ssize_t i = 0; i < n; i++)
		printf(buf[i] >= 32 ? "%c" : "\\x%02x", buf[i]);
	printf("\n");

	/* 2. Canonical mode on the receiver: read() returns whole lines,
	 *    ICRNL maps CR to NL, VERASE (DEL) removes the previous char. */
	t.c_lflag |= ICANON;
	t.c_iflag |= ICRNL;
	tcsetattr(b, TCSANOW, &t);
	write(a, "hel", 3);
	n = read_timeout(b, buf, sizeof(buf), 200);
	printf("2. canonical, partial line: read returned %zd (no newline yet)\n", n);
	write(a, "lx\x7fo\r", 5);
	n = read_timeout(b, buf, sizeof(buf), 500);
	printf("   after \"lx<DEL>o<CR>\": %zd bytes \"%.*s\"\n", n,
	       (int)(n > 0 ? n - 1 : 0), buf);

	/* 3. Speed change goes through the driver's set_termios(). */
	cfsetspeed(&t, B9600);
	tcsetattr(b, TCSANOW, &t);
	tcgetattr(b, &t);
	printf("3. after cfsetspeed(B9600): ospeed is %s\n",
	       cfgetospeed(&t) == B9600 ? "B9600" : "unchanged");
	close(a);
	close(b);
	return 0;
}
