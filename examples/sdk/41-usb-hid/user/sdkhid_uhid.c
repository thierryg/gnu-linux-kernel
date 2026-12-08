// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkhid_uhid - emulate the "SDK macro pad" HID device from user space with
 * /dev/uhid (the transport used by Bluetooth HID daemons and HID test
 * suites). The kernel sees a HID device on bus USB, 1209:0005, and binds
 * the sdkhid driver to it exactly as if it were plugged in.
 *
 *   sdkhid_uhid desc        write the binary report descriptor to stdout
 *   sdkhid_uhid < script    create the device, run commands from stdin:
 *       buttons MASK        input report 1 (bit0..3 = buttons 1..4)
 *       dial N              input report 1 with a relative dial move N
 *       sensor A B          input report 4 (two u16)
 *       sleep MS            wait (still answering the kernel)
 *   and answer the kernel's requests: GET/SET_REPORT of the mode feature
 *   report, OUTPUT reports (LEDs). EOF destroys the device.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/uhid.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sdkhid_desc.h"

static unsigned char mode = 1;	/* the device's feature register */

static int uhid_write(int fd, const struct uhid_event *ev)
{
	ssize_t r = write(fd, ev, sizeof(*ev));

	if (r != sizeof(*ev)) {
		perror("write /dev/uhid");
		return -1;
	}
	return 0;
}

static int send_input(int fd, const unsigned char *data, size_t n)
{
	struct uhid_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = UHID_INPUT2;
	ev.u.input2.size = n;
	memcpy(ev.u.input2.data, data, n);
	return uhid_write(fd, &ev);
}

/* One event from the kernel: print it, answer requests. */
static int handle_kernel(int fd)
{
	struct uhid_event ev, re;
	ssize_t r;

	r = read(fd, &ev, sizeof(ev));
	if (r <= 0) {
		perror("read /dev/uhid");
		return -1;
	}
	memset(&re, 0, sizeof(re));
	switch (ev.type) {
	case UHID_START:
		printf("uhid: START (dev_flags 0x%llx)\n",
		       (unsigned long long)ev.u.start.dev_flags);
		break;
	case UHID_STOP:
		printf("uhid: STOP\n");
		break;
	case UHID_OPEN:
		printf("uhid: OPEN (a driver/user opened the device)\n");
		break;
	case UHID_CLOSE:
		printf("uhid: CLOSE\n");
		break;
	case UHID_OUTPUT:
		printf("uhid: OUTPUT report %u, %u bytes: LEDs = 0x%02x\n",
		       ev.u.output.data[0], ev.u.output.size,
		       ev.u.output.size > 1 ? ev.u.output.data[1] : 0);
		break;
	case UHID_GET_REPORT:
		printf("uhid: GET_REPORT id %u -> mode %u\n", ev.u.get_report.rnum, mode);
		re.type = UHID_GET_REPORT_REPLY;
		re.u.get_report_reply.id = ev.u.get_report.id;
		if (ev.u.get_report.rnum != 3) {
			re.u.get_report_reply.err = EIO;
		} else {
			re.u.get_report_reply.size = 2;
			re.u.get_report_reply.data[0] = 3;
			re.u.get_report_reply.data[1] = mode;
		}
		return uhid_write(fd, &re);
	case UHID_SET_REPORT:
		printf("uhid: SET_REPORT id %u, %u bytes: mode = %u\n",
		       ev.u.set_report.rnum, ev.u.set_report.size,
		       ev.u.set_report.size > 1 ? ev.u.set_report.data[1] : 0);
		re.type = UHID_SET_REPORT_REPLY;
		re.u.set_report_reply.id = ev.u.set_report.id;
		if (ev.u.set_report.rnum == 3 && ev.u.set_report.size > 1)
			mode = ev.u.set_report.data[1];
		else
			re.u.set_report_reply.err = EIO;
		return uhid_write(fd, &re);
	default:
		printf("uhid: event %u\n", ev.type);
	}
	fflush(stdout);
	return 0;
}

/* Wait ms milliseconds while serving kernel requests. */
static int serve(int fd, int ms)
{
	struct timespec t0, t;
	struct pollfd p = { .fd = fd, .events = POLLIN };
	int left = ms;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (left > 0) {
		int r = poll(&p, 1, left);

		if (r < 0)
			return -1;
		if (r > 0 && handle_kernel(fd))
			return -1;
		clock_gettime(CLOCK_MONOTONIC, &t);
		left = ms - (int)((t.tv_sec - t0.tv_sec) * 1000 +
				  (t.tv_nsec - t0.tv_nsec) / 1000000);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct uhid_event ev;
	struct pollfd p[2];
	char line[128];
	unsigned char buttons = 0;
	int fd, a, b;

	if (argc > 1 && !strcmp(argv[1], "desc")) {
		fwrite(sdkhid_rdesc, 1, sizeof(sdkhid_rdesc), stdout);
		return 0;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	/*
	 * stdin unbuffered: with poll() on fd 0, a buffered fgets() would
	 * swallow several lines at once and poll() would then wait for more.
	 */
	setvbuf(stdin, NULL, _IONBF, 0);
	fd = open("/dev/uhid", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("/dev/uhid");
		return 1;
	}
	memset(&ev, 0, sizeof(ev));
	ev.type = UHID_CREATE2;
	strcpy((char *)ev.u.create2.name, "SDK macro pad");
	strcpy((char *)ev.u.create2.phys, "sdkhid-uhid/input0");
	strcpy((char *)ev.u.create2.uniq, "SDK0005");
	ev.u.create2.rd_size = sizeof(sdkhid_rdesc);
	ev.u.create2.bus = BUS_USB;
	ev.u.create2.vendor = 0x1209;
	ev.u.create2.product = 0x0005;
	ev.u.create2.version = 0x0100;
	memcpy(ev.u.create2.rd_data, sdkhid_rdesc, sizeof(sdkhid_rdesc));
	if (uhid_write(fd, &ev))
		return 1;
	printf("uhid: CREATE2 sent (%zu-byte descriptor)\n", sizeof(sdkhid_rdesc));

	p[0] = (struct pollfd){ .fd = STDIN_FILENO, .events = POLLIN };
	p[1] = (struct pollfd){ .fd = fd, .events = POLLIN };
	for (;;) {
		if (poll(p, 2, -1) < 0)
			break;
		if (p[1].revents & POLLIN && handle_kernel(fd))
			break;
		if (!(p[0].revents & (POLLIN | POLLHUP)))
			continue;
		if (!fgets(line, sizeof(line), stdin))
			break;		/* EOF: done */
		if (sscanf(line, "buttons %i", &a) == 1) {
			unsigned char r[3] = { 1, (unsigned char)(a & 0x0f), 0 };

			buttons = r[1];
			send_input(fd, r, sizeof(r));
		} else if (sscanf(line, "dial %i", &a) == 1) {
			unsigned char r[3] = { 1, buttons, (unsigned char)a };

			send_input(fd, r, sizeof(r));
		} else if (sscanf(line, "sensor %i %i", &a, &b) == 2) {
			unsigned char r[5] = { 4, a & 0xff, (a >> 8) & 0xff,
					       b & 0xff, (b >> 8) & 0xff };

			send_input(fd, r, sizeof(r));
		} else if (sscanf(line, "sleep %i", &a) == 1) {
			serve(fd, a);
		} else {
			fprintf(stderr, "unknown command: %s", line);
		}
	}
	serve(fd, 200);
	memset(&ev, 0, sizeof(ev));
	ev.type = UHID_DESTROY;
	uhid_write(fd, &ev);
	printf("uhid: DESTROY sent\n");
	close(fd);
	return 0;
}
