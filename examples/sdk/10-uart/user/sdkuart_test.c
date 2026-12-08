// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkuart_test.c - termios test of a null-modem pair of serial ports:
 * raw mode, data transfer, real throughput at two speeds, modem lines
 * (TIOCMGET/TIOCMSET, TIOCMIWAIT), break, framing errors on a speed
 * mismatch, counters (TIOCGICOUNT), and RTS/CTS flow control.
 *
 *   sdkuart_test /dev/ttySDK0 /dev/ttySDK1
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/serial.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAILED: %s (line %d)\n", #c, __LINE__); \
			fails++; } } while (0)

static int open_raw(const char *path, speed_t speed)
{
	struct termios t;
	int fd = open(path, O_RDWR | O_NOCTTY);

	if (fd < 0) {
		perror(path);
		exit(1);
	}
	tcgetattr(fd, &t);
	cfmakeraw(&t);			/* no echo, no line editing, 8N1 */
	t.c_cflag |= CLOCAL | CREAD;
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 5;		/* read() returns after 0.5 s of silence */
	cfsetspeed(&t, speed);
	tcsetattr(fd, TCSANOW, &t);
	tcflush(fd, TCIOFLUSH);
	return fd;
}

static void set_speed(int fd, speed_t speed)
{
	struct termios t;

	tcgetattr(fd, &t);
	cfsetspeed(&t, speed);
	tcsetattr(fd, TCSADRAIN, &t);
}

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Read exactly n bytes (or until a 0.5 s silence). */
static size_t read_n(int fd, char *buf, size_t n)
{
	size_t got = 0;
	ssize_t r;

	while (got < n && (r = read(fd, buf + got, n - got)) > 0)
		got += r;
	return got;
}

static void throughput(int a, int b, speed_t speed, int baud)
{
	static char out[2000], in[2000];
	double t0, dt;
	size_t i, got;

	for (i = 0; i < sizeof(out); i++)
		out[i] = 'A' + i % 26;
	set_speed(a, speed);
	set_speed(b, speed);
	t0 = now();
	CHECK(write(a, out, sizeof(out)) == sizeof(out));
	got = read_n(b, in, sizeof(in));
	dt = now() - t0;
	printf("%6d baud: %zu bytes in %.2f s = %.0f bytes/s (theory %d)\n",
	       baud, got, dt, got / dt, baud / 10);
	CHECK(got == sizeof(out) && !memcmp(in, out, got));
}

static void lines(int fd, const char *name)
{
	int m = 0;

	ioctl(fd, TIOCMGET, &m);
	printf("%s: %s %s %s %s %s\n", name, m & TIOCM_RTS ? "RTS" : "rts",
	       m & TIOCM_DTR ? "DTR" : "dtr", m & TIOCM_CTS ? "CTS" : "cts",
	       m & TIOCM_DSR ? "DSR" : "dsr", m & TIOCM_CAR ? "DCD" : "dcd");
}

int main(int argc, char **argv)
{
	struct serial_icounter_struct ic;
	struct serial_struct ser;
	struct termios t;
	char buf[256];
	int a, b, m, bit;
	size_t n;

	if (argc < 3) {
		fprintf(stderr, "usage: %s TTY_A TTY_B\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	a = open_raw(argv[1], B115200);
	b = open_raw(argv[2], B115200);

	CHECK(ioctl(a, TIOCGSERIAL, &ser) == 0);
	printf("TIOCGSERIAL: type %d line %d baud_base %d xmit_fifo_size %d\n",
	       ser.type, ser.line, ser.baud_base, ser.xmit_fifo_size);

	/* 1. Data, both ways. */
	CHECK(write(a, "ping\n", 5) == 5);
	n = read_n(b, buf, 5);
	printf("A->B: %.*s", (int)n, buf);
	CHECK(n == 5 && !memcmp(buf, "ping\n", 5));
	CHECK(write(b, "pong\n", 5) == 5);
	n = read_n(a, buf, 5);
	printf("B->A: %.*s", (int)n, buf);
	CHECK(n == 5 && !memcmp(buf, "pong\n", 5));

	/* 2. The baud rate is real. */
	throughput(a, b, B9600, 9600);
	throughput(a, b, B115200, 115200);

	/* 3. Modem lines: A's RTS is B's CTS, A's DTR is B's DSR and DCD. */
	lines(a, "A");
	lines(b, "B");
	bit = TIOCM_RTS;
	CHECK(ioctl(a, TIOCMBIC, &bit) == 0);
	usleep(20000);
	lines(b, "B after A drops RTS");
	ioctl(b, TIOCMGET, &m);
	CHECK(!(m & TIOCM_CTS));
	if (fork() == 0) {		/* raise RTS on A in 100 ms */
		usleep(100000);
		bit = TIOCM_RTS;
		ioctl(a, TIOCMBIS, &bit);
		_exit(0);
	}
	CHECK(ioctl(b, TIOCMIWAIT, TIOCM_CTS) == 0);	/* sleeps until CTS moves */
	lines(b, "B woken by TIOCMIWAIT");

	/* 4. Hardware flow control: B holds RTS low, so A (CRTSCTS) must stop. */
	tcgetattr(a, &t);
	t.c_cflag |= CRTSCTS;
	tcsetattr(a, TCSANOW, &t);
	bit = TIOCM_RTS;
	ioctl(b, TIOCMBIC, &bit);
	usleep(20000);
	CHECK(write(a, "held", 4) == 4);
	n = read_n(b, buf, 4);
	printf("CRTSCTS, peer RTS low: %zu bytes received\n", n);
	CHECK(n == 0);
	ioctl(b, TIOCMBIS, &bit);
	n = read_n(b, buf, 4);
	printf("CRTSCTS, peer RTS high: %zu bytes received: %.*s\n", n, (int)n, buf);
	CHECK(n == 4);
	t.c_cflag &= ~CRTSCTS;
	tcsetattr(a, TCSANOW, &t);

	/* 5. Break: received as a NUL with PARMRK-less raw mode, counted in brk. */
	tcsendbreak(a, 0);
	usleep(50000);
	n = read_n(b, buf, sizeof(buf));
	CHECK(ioctl(b, TIOCGICOUNT, &ic) == 0);
	printf("break: %zu byte(s) read, icount.brk=%d\n", n, ic.brk);
	CHECK(ic.brk == 1);

	/* 6. Speed mismatch: framing errors (dropped in raw mode with IGNPAR). */
	set_speed(b, B9600);
	CHECK(write(a, "garbage", 7) == 7);
	n = read_n(b, buf, sizeof(buf));
	CHECK(ioctl(b, TIOCGICOUNT, &ic) == 0);
	printf("115200 -> 9600: %zu byte(s) read, icount.frame=%d rx=%d\n",
	       n, ic.frame, ic.rx);
	CHECK(ic.frame == 7);
	CHECK(ioctl(a, TIOCGICOUNT, &ic) == 0);
	printf("A counters: tx=%d rx=%d frame=%d brk=%d cts=%d dsr=%d dcd=%d\n",
	       ic.tx, ic.rx, ic.frame, ic.brk, ic.cts, ic.dsr, ic.dcd);

	close(a);
	close(b);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
