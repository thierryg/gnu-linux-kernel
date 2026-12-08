// SPDX-License-Identifier: BSD-3-Clause
/*
 * evdump.c - a minimal evtest: identify an evdev node with the EVIOC*
 * ioctls, optionally remap a scancode or switch an LED, then print events.
 *
 *   evdump /dev/input/eventN COUNT [-k SCAN KEYCODE] [-l LED VALUE]
 *
 * EVIOCGNAME/EVIOCGPHYS/EVIOCGID  identity
 * EVIOCGBIT(0)/EVIOCGBIT(EV_KEY)  supported event types and keys
 * EVIOCGABS(axis)                 range, fuzz, flat of absolute axes
 * EVIOCGKEYCODE_V2/EVIOCSKEYCODE_V2  scancode <-> keycode table
 * EVIOCGREP                       autorepeat delay/period
 * write(EV_LED)                   drives the device's ->event() callback
 * read()                          struct input_event, until COUNT EV_KEY/EV_ABS
 */
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define NBITS(x)	((((x) - 1) / (8 * sizeof(long))) + 1)
#define LBITS		(8 * sizeof(long))
#define TEST(b, a)	(((a)[(b) / LBITS] >> ((b) % LBITS)) & 1)

static const char *type_name(unsigned int t)
{
	switch (t) {
	case EV_SYN: return "EV_SYN";
	case EV_KEY: return "EV_KEY";
	case EV_REL: return "EV_REL";
	case EV_ABS: return "EV_ABS";
	case EV_MSC: return "EV_MSC";
	case EV_LED: return "EV_LED";
	case EV_REP: return "EV_REP";
	default: return "EV_?";
	}
}

int main(int argc, char **argv)
{
	unsigned long evbits[NBITS(EV_MAX + 1)] = { 0 };
	unsigned long keybits[NBITS(KEY_MAX + 1)] = { 0 };
	unsigned long absbits[NBITS(ABS_MAX + 1)] = { 0 };
	char name[128] = "", phys[128] = "";
	unsigned int rep[2], t, k, count, n = 0;
	struct input_id id;
	int fd, i;

	if (argc < 3) {
		fprintf(stderr, "usage: %s DEV COUNT [-k SCAN KEY] [-l LED VAL]\n",
			argv[0]);
		return 2;
	}
	count = strtoul(argv[2], NULL, 0);
	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	ioctl(fd, EVIOCGNAME(sizeof(name)), name);
	ioctl(fd, EVIOCGPHYS(sizeof(phys)), phys);
	ioctl(fd, EVIOCGID, &id);
	printf("name \"%s\" phys \"%s\" bus 0x%x vendor 0x%04x product 0x%04x\n",
	       name, phys, id.bustype, id.vendor, id.product);

	ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits);
	printf("types:");
	for (t = 0; t < EV_MAX; t++)
		if (TEST(t, evbits))
			printf(" %s", type_name(t));
	printf("\n");
	if (TEST(EV_KEY, evbits)) {
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);
		printf("keys:");
		for (k = 0; k < KEY_MAX; k++)
			if (TEST(k, keybits))
				printf(" %u", k);
		printf("\n");
	}
	if (TEST(EV_ABS, evbits)) {
		ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);
		for (k = 0; k < ABS_MAX; k++) {
			struct input_absinfo ai;

			if (!TEST(k, absbits) || ioctl(fd, EVIOCGABS(k), &ai))
				continue;
			printf("abs %u: value %d min %d max %d fuzz %d flat %d\n",
			       k, ai.value, ai.minimum, ai.maximum, ai.fuzz, ai.flat);
		}
	}
	if (TEST(EV_REP, evbits) && !ioctl(fd, EVIOCGREP, rep))
		printf("autorepeat: delay %u ms period %u ms\n", rep[0], rep[1]);

	for (i = 3; i < argc; i++) {
		if (!strcmp(argv[i], "-k") && i + 2 < argc) {
			struct input_keymap_entry ke = { .len = 4 };
			unsigned int scan = strtoul(argv[i + 1], NULL, 0);

			memcpy(ke.scancode, &scan, 4);
			ioctl(fd, EVIOCGKEYCODE_V2, &ke);
			printf("scancode %u: keycode %u", scan, ke.keycode);
			ke.keycode = strtoul(argv[i + 2], NULL, 0);
			if (ioctl(fd, EVIOCSKEYCODE_V2, &ke) < 0) {
				perror("EVIOCSKEYCODE_V2");
				return 1;
			}
			printf(" -> %u\n", ke.keycode);
			i += 2;
		} else if (!strcmp(argv[i], "-l") && i + 2 < argc) {
			struct input_event ev[2] = {
				{ .type = EV_LED,
				  .code = strtoul(argv[i + 1], NULL, 0),
				  .value = atoi(argv[i + 2]) },
				{ .type = EV_SYN, .code = SYN_REPORT },
			};

			if (write(fd, ev, sizeof(ev)) != sizeof(ev)) {
				perror("write EV_LED");
				return 1;
			}
			printf("LED %u set to %d\n", ev[0].code, ev[0].value);
			i += 2;
		}
	}
	printf("ready\n");
	fflush(stdout);

	while (n < count) {
		struct pollfd pfd = { .fd = fd, .events = POLLIN };
		struct input_event ev;

		if (poll(&pfd, 1, 5000) <= 0) {
			fprintf(stderr, "timeout after %u events\n", n);
			return 1;
		}
		if (read(fd, &ev, sizeof(ev)) != sizeof(ev)) {
			perror("read");
			return 1;
		}
		printf("%s code %u value %d\n", type_name(ev.type), ev.code,
		       ev.value);
		if (ev.type == EV_KEY || ev.type == EV_ABS)
			n++;
	}
	close(fd);
	return 0;
}
