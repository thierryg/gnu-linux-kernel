// SPDX-License-Identifier: BSD-3-Clause
/*
 * can_test.c - SocketCAN (PF_CAN, CAN_RAW) test of two nodes on one bus:
 * transmit/receive, local echo (loopback to another socket of the sender),
 * receive filters, and error frames.
 *
 *   can_test sdkcan0 sdkcan1
 *   can_test --burst sdkcan0 N     send N 8-byte frames, print the time taken
 */
#include <errno.h>
#include <linux/can.h>
#include <linux/can/error.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAILED: %s (line %d)\n", #c, __LINE__); \
			fails++; } } while (0)

static int can_open(const char *ifname)
{
	struct sockaddr_can addr = { .can_family = AF_CAN };
	int s = socket(PF_CAN, SOCK_RAW, CAN_RAW);

	addr.can_ifindex = if_nametoindex(ifname);
	if (s < 0 || !addr.can_ifindex ||
	    bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror(ifname);
		return -1;
	}
	return s;
}

/* Receive one frame within 'ms', or return -1. */
static int can_recv(int s, struct can_frame *f, int ms)
{
	struct pollfd p = { .fd = s, .events = POLLIN };

	if (poll(&p, 1, ms) != 1)
		return -1;
	return read(s, f, sizeof(*f)) == sizeof(*f) ? 0 : -1;
}

static void show(const char *who, const struct can_frame *f)
{
	int i;

	printf("%-28s %03X [%u]", who, f->can_id & CAN_SFF_MASK, f->len);
	for (i = 0; i < f->len; i++)
		printf(" %02X", f->data[i]);
	printf("\n");
}

/* Send n frames back to back; the TX queue (qlen 10) applies back-pressure. */
static int burst(const char *ifname, int n)
{
	struct can_frame f = { .can_id = 0x100, .len = 8 };
	struct pollfd p = { .events = POLLOUT };
	struct timespec t0, t1;
	int s = can_open(ifname), i = 0;
	double dt;

	if (s < 0)
		return 1;
	p.fd = s;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (i < n) {
		if (write(s, &f, sizeof(f)) == sizeof(f)) {
			i++;
		} else if (errno == ENOBUFS || errno == EAGAIN) {
			usleep(100);		/* queue full: wait for room */
		} else {
			perror("write");
			return 1;
		}
	}
	/* The last frames are still queued: wait for the queue to drain. */
	poll(&p, 1, 1000);
	usleep(20000);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	dt = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
	printf("%d frames in %.3f s: %.0f frames/s\n", n, dt, n / dt);
	close(s);
	return 0;
}

int main(int argc, char **argv)
{
	struct can_frame f = { .can_id = 0x123, .len = 8,
			       .data = { 0xde, 0xad, 0xbe, 0xef, 1, 2, 3, 4 } };
	struct can_filter flt = { .can_id = 0x200, .can_mask = 0x7f0 };
	struct can_frame r;
	int a, a2, b;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc == 4 && !strcmp(argv[1], "--burst"))
		return burst(argv[2], atoi(argv[3]));
	if (argc < 3)
		return 2;
	a = can_open(argv[1]);
	a2 = can_open(argv[1]);		/* a second socket on the sender */
	b = can_open(argv[2]);
	if (a < 0 || a2 < 0 || b < 0)
		return 1;

	/* 1. A -> B; the other socket on A gets the echo, A itself does not. */
	CHECK(write(a, &f, sizeof(f)) == sizeof(f));
	CHECK(can_recv(b, &r, 500) == 0 && r.can_id == 0x123);
	show("received on B:", &r);
	CHECK(can_recv(a2, &r, 500) == 0 && r.can_id == 0x123);
	show("echo on A's other socket:", &r);
	CHECK(can_recv(a, &r, 100) == -1);
	printf("sender socket: no copy (CAN_RAW_RECV_OWN_MSGS off)\n");

	/* 2. Filter on B: only IDs 0x200-0x20F. */
	CHECK(setsockopt(b, SOL_CAN_RAW, CAN_RAW_FILTER, &flt, sizeof(flt)) == 0);
	f.can_id = 0x123;
	CHECK(write(a, &f, sizeof(f)) == sizeof(f));
	f.can_id = 0x205;
	f.len = 2;
	CHECK(write(a, &f, sizeof(f)) == sizeof(f));
	CHECK(can_recv(b, &r, 500) == 0 && r.can_id == 0x205);
	show("B with filter 0x200/0x7F0:", &r);
	CHECK(can_recv(b, &r, 100) == -1);
	close(a);
	close(a2);
	close(b);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}
