// SPDX-License-Identifier: BSD-3-Clause
/*
 * sdkhid_events - a tiny evtest: print the events of an input device.
 *   sdkhid_events /dev/input/eventN MAX_EVENTS TIMEOUT_MS
 * Prints the device name and capabilities, then each event (EV_SYN reports
 * shown as "--- SYN"), until MAX_EVENTS non-SYN events or the timeout.
 */
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *key_name(unsigned int c)
{
	switch (c) {
	case KEY_PLAYPAUSE: return "KEY_PLAYPAUSE";
	case KEY_NEXTSONG: return "KEY_NEXTSONG";
	case KEY_PREVIOUSSONG: return "KEY_PREVIOUSSONG";
	case KEY_MUTE: return "KEY_MUTE";
	case KEY_A: return "KEY_A";
	case BTN_0: return "BTN_0";
	case BTN_1: return "BTN_1";
	default: return "KEY_?";
	}
}

int main(int argc, char **argv)
{
	unsigned long evbits = 0, relbits = 0;
	struct input_event ev;
	struct pollfd p;
	char name[128] = "";
	int fd, max, timeout, n = 0;

	if (argc < 4) {
		fprintf(stderr, "usage: %s /dev/input/eventN MAX TIMEOUT_MS\n", argv[0]);
		return 2;
	}
	max = atoi(argv[2]);
	timeout = atoi(argv[3]);
	fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	ioctl(fd, EVIOCGNAME(sizeof(name)), name);
	ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), &evbits);
	ioctl(fd, EVIOCGBIT(EV_REL, sizeof(relbits)), &relbits);
	printf("name \"%s\": EV_KEY %s, EV_REL %s (REL_DIAL %s)\n", name,
	       evbits & (1 << EV_KEY) ? "yes" : "no",
	       evbits & (1 << EV_REL) ? "yes" : "no",
	       relbits & (1 << REL_DIAL) ? "yes" : "no");
	fflush(stdout);
	p.fd = fd;
	p.events = POLLIN;
	while (n < max && poll(&p, 1, timeout) > 0) {
		if (read(fd, &ev, sizeof(ev)) != sizeof(ev))
			break;
		switch (ev.type) {
		case EV_SYN:
			printf("--- SYN\n");
			break;
		case EV_KEY:
			printf("EV_KEY %-16s %d\n", key_name(ev.code), ev.value);
			n++;
			break;
		case EV_REL:
			printf("EV_REL %-16s %d\n",
			       ev.code == REL_DIAL ? "REL_DIAL" : "REL_?",
			       ev.value);
			n++;
			break;
		case EV_MSC:
			printf("EV_MSC code %u value 0x%x\n", ev.code, ev.value);
			break;
		default:
			printf("type %u code %u value %d\n", ev.type, ev.code, ev.value);
			n++;
		}
		fflush(stdout);
	}
	printf("%d events\n", n);
	close(fd);
	return 0;
}
