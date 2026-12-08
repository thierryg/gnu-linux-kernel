// SPDX-License-Identifier: BSD-3-Clause
/*
 * hwmon_dump.c - a tiny "sensors": find a hwmon device by name and print
 * its standard attributes; optionally wait for an alarm with poll().
 *
 *   hwmon_dump NAME                 print every attribute
 *   hwmon_dump NAME -w ATTR SECS    wait until ATTR changes (POLLPRI)
 *
 * The hwmon core calls sysfs_notify() on the attribute when the driver
 * calls hwmon_notify_event(): poll() then returns POLLPRI|POLLERR and the
 * file must be re-read from offset 0.
 */
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CLASS "/sys/class/hwmon"

static int read_attr(const char *dir, const char *name, char *buf, size_t len)
{
	char path[512];
	ssize_t n;
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, buf, len - 1);
	close(fd);
	if (n < 0)
		return -1;
	buf[n] = '\0';
	buf[strcspn(buf, "\n")] = '\0';
	return 0;
}

static int cmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
	char dir[300] = "", buf[64], *names[128];
	struct dirent *de;
	int n = 0, i;
	DIR *d;

	if (argc < 2) {
		fprintf(stderr, "usage: %s NAME [-w ATTR SECS]\n", argv[0]);
		return 2;
	}
	d = opendir(CLASS);
	while (d && (de = readdir(d))) {
		char p[300];

		if (strncmp(de->d_name, "hwmon", 5))
			continue;
		snprintf(p, sizeof(p), CLASS "/%s", de->d_name);
		if (!read_attr(p, "name", buf, sizeof(buf)) &&
		    !strcmp(buf, argv[1]))
			strcpy(dir, p);
	}
	if (d)
		closedir(d);
	if (!*dir) {
		fprintf(stderr, "no hwmon device named %s\n", argv[1]);
		return 1;
	}

	if (argc == 5 && !strcmp(argv[2], "-w")) {
		char path[512];
		struct pollfd pfd;

		snprintf(path, sizeof(path), "%s/%s", dir, argv[3]);
		pfd.fd = open(path, O_RDONLY);
		if (pfd.fd < 0) {
			perror(path);
			return 1;
		}
		pfd.events = POLLPRI | POLLERR;
		n = read(pfd.fd, buf, sizeof(buf) - 1);	/* arm the notification */
		buf[n > 0 ? n - 1 : 0] = '\0';
		printf("%s = %s, waiting...\n", argv[3], buf);
		fflush(stdout);
		if (poll(&pfd, 1, atoi(argv[4]) * 1000) <= 0) {
			fprintf(stderr, "no notification\n");
			return 1;
		}
		lseek(pfd.fd, 0, SEEK_SET);
		n = read(pfd.fd, buf, sizeof(buf) - 1);
		buf[n > 0 ? n - 1 : 0] = '\0';
		printf("notified (revents 0x%x): %s = %s\n", pfd.revents, argv[3],
		       buf);
		close(pfd.fd);
		return 0;
	}

	/* Collect the sensor attributes: "type<N>_item", "pwm<N>", chip ones. */
	d = opendir(dir);
	while (d && (de = readdir(d)) && n < 128)
		if (strchr(de->d_name, '_') || !strncmp(de->d_name, "pwm", 3))
			names[n++] = strdup(de->d_name);
	if (d)
		closedir(d);
	qsort(names, n, sizeof(names[0]), cmp);
	printf("%s (%s)\n", argv[1], dir);
	for (i = 0; i < n; i++) {
		if (!read_attr(dir, names[i], buf, sizeof(buf)))
			printf("  %-20s %s\n", names[i], buf);
		free(names[i]);
	}
	return 0;
}
