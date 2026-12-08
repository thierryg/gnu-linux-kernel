// SPDX-License-Identifier: BSD-3-Clause
/*
 * uinput_demo.c - an input device implemented in user space through
 * /dev/uinput (the user-space counterpart of vinput.c).
 *
 *   uinput_demo NAME
 *
 * UI_SET_EVBIT/UI_SET_KEYBIT  capabilities (before creation)
 * UI_ABS_SETUP                one absolute axis with range/fuzz/flat
 * UI_DEV_SETUP                name and ids (uinput >= 5)
 * UI_DEV_CREATE               registers a real input_dev in the kernel
 * UI_GET_SYSNAME              "inputN" under /sys/devices/virtual/input/
 * write(struct input_event)   injects events (key A press/release, ABS_X)
 * UI_DEV_DESTROY              unregisters it
 *
 * The program prints the event node, then waits for a line on stdin
 * before emitting, so that a reader can open the node first.
 */
#include <dirent.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int emit(int fd, int type, int code, int value)
{
	struct input_event ev = { .type = type, .code = code, .value = value };

	return write(fd, &ev, sizeof(ev)) == sizeof(ev) ? 0 : -1;
}

int main(int argc, char **argv)
{
	struct uinput_abs_setup abs = {
		.code = ABS_X,
		.absinfo = { .minimum = 0, .maximum = 255, .fuzz = 0 },
	};
	struct uinput_setup us = {
		.id = { .bustype = BUS_VIRTUAL, .vendor = 0x1234,
			.product = 0x5678, .version = 1 },
	};
	char sysname[64], path[128], line[16];
	struct dirent *de;
	int fd, version;
	DIR *d;

	fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		perror("/dev/uinput");
		return 1;
	}
	if (ioctl(fd, UI_GET_VERSION, &version) == 0)
		printf("uinput version %d\n", version);

	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_KEYBIT, KEY_A);
	ioctl(fd, UI_SET_EVBIT, EV_ABS);
	if (ioctl(fd, UI_ABS_SETUP, &abs) < 0) {
		perror("UI_ABS_SETUP");
		return 1;
	}
	snprintf(us.name, sizeof(us.name), "%s", argc > 1 ? argv[1] : "uinput-demo");
	if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
		perror("UI_DEV_SETUP/CREATE");
		return 1;
	}
	if (ioctl(fd, UI_GET_SYSNAME(sizeof(sysname)), sysname) < 0) {
		perror("UI_GET_SYSNAME");
		return 1;
	}
	snprintf(path, sizeof(path), "/sys/devices/virtual/input/%s", sysname);
	d = opendir(path);
	while (d && (de = readdir(d)))
		if (!strncmp(de->d_name, "event", 5))
			printf("created %s: /dev/input/%s\n", sysname, de->d_name);
	if (d)
		closedir(d);
	fflush(stdout);

	if (!fgets(line, sizeof(line), stdin))	/* wait for the reader */
		return 1;

	emit(fd, EV_KEY, KEY_A, 1);
	emit(fd, EV_SYN, SYN_REPORT, 0);
	emit(fd, EV_KEY, KEY_A, 0);
	emit(fd, EV_SYN, SYN_REPORT, 0);
	emit(fd, EV_ABS, ABS_X, 200);
	emit(fd, EV_SYN, SYN_REPORT, 0);
	usleep(200000);

	ioctl(fd, UI_DEV_DESTROY);
	close(fd);
	printf("destroyed %s\n", sysname);
	return 0;
}
