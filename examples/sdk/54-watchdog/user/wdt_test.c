// SPDX-License-Identifier: BSD-3-Clause
/*
 * wdt_test.c - exercise a watchdog through the WDIOC_* ioctls.
 *
 *   wdt_test info   /dev/watchdogN       print identity, options, status
 *   wdt_test ping   /dev/watchdogN N     timeout 3 s, ping N times, magic close
 *   wdt_test expire /dev/watchdogN       timeout 2 s, pretimeout 1 s, no ping
 *   wdt_test noclose /dev/watchdogN      close without the magic 'V'
 */
#include <fcntl.h>
#include <linux/watchdog.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int xioctl(int fd, unsigned long req, void *arg, const char *name)
{
	if (ioctl(fd, req, arg) < 0) {
		perror(name);
		exit(1);
	}
	return 0;
}

static void print_options(unsigned int o)
{
	static const struct { unsigned int bit; const char *name; } t[] = {
		{ WDIOF_OVERHEAT, "OVERHEAT" },	{ WDIOF_FANFAULT, "FANFAULT" },
		{ WDIOF_EXTERN1, "EXTERN1" },	{ WDIOF_EXTERN2, "EXTERN2" },
		{ WDIOF_POWERUNDER, "POWERUNDER" }, { WDIOF_CARDRESET, "CARDRESET" },
		{ WDIOF_POWEROVER, "POWEROVER" }, { WDIOF_SETTIMEOUT, "SETTIMEOUT" },
		{ WDIOF_MAGICCLOSE, "MAGICCLOSE" }, { WDIOF_PRETIMEOUT, "PRETIMEOUT" },
		{ WDIOF_ALARMONLY, "ALARMONLY" }, { WDIOF_KEEPALIVEPING, "KEEPALIVEPING" },
	};
	unsigned int i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (o & t[i].bit)
			printf(" %s", t[i].name);
	printf("\n");
}

static void info(int fd)
{
	struct watchdog_info wi;
	int v;

	xioctl(fd, WDIOC_GETSUPPORT, &wi, "WDIOC_GETSUPPORT");
	printf("identity \"%s\" firmware %u\noptions:", wi.identity,
	       wi.firmware_version);
	print_options(wi.options);
	xioctl(fd, WDIOC_GETTIMEOUT, &v, "WDIOC_GETTIMEOUT");
	printf("timeout %d s\n", v);
	xioctl(fd, WDIOC_GETPRETIMEOUT, &v, "WDIOC_GETPRETIMEOUT");
	printf("pretimeout %d s\n", v);
	xioctl(fd, WDIOC_GETBOOTSTATUS, &v, "WDIOC_GETBOOTSTATUS");
	printf("bootstatus 0x%x:", v);
	print_options(v);
	xioctl(fd, WDIOC_GETSTATUS, &v, "WDIOC_GETSTATUS");
	printf("status 0x%x\n", v);
}

/* Writing 'V' arms magic close: the next close() stops the watchdog. */
static void magic_close(int fd)
{
	if (write(fd, "V", 1) != 1)
		perror("write V");
	close(fd);
	printf("magic close done\n");
}

int main(int argc, char **argv)
{
	int fd, v, i;

	if (argc < 3) {
		fprintf(stderr, "usage: %s info|ping|expire|noclose DEV [N]\n",
			argv[0]);
		return 2;
	}
	/* open() starts the watchdog. */
	fd = open(argv[2], O_WRONLY | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[2]);
		return 1;
	}

	if (!strcmp(argv[1], "info")) {
		info(fd);
		magic_close(fd);
	} else if (!strcmp(argv[1], "ping")) {
		int n = argc > 3 ? atoi(argv[3]) : 3;

		v = 3;
		xioctl(fd, WDIOC_SETTIMEOUT, &v, "WDIOC_SETTIMEOUT");
		printf("timeout set to %d s\n", v);
		for (i = 1; i <= n; i++) {
			sleep(1);
			xioctl(fd, WDIOC_GETTIMELEFT, &v, "WDIOC_GETTIMELEFT");
			printf("ping %d (time left before ping: %d s)\n", i, v);
			xioctl(fd, WDIOC_KEEPALIVE, NULL, "WDIOC_KEEPALIVE");
		}
		magic_close(fd);
	} else if (!strcmp(argv[1], "expire")) {
		v = 2;
		xioctl(fd, WDIOC_SETTIMEOUT, &v, "WDIOC_SETTIMEOUT");
		v = 1;
		xioctl(fd, WDIOC_SETPRETIMEOUT, &v, "WDIOC_SETPRETIMEOUT");
		printf("timeout 2 s, pretimeout 1 s, not pinging...\n");
		fflush(stdout);
		sleep(3);
		xioctl(fd, WDIOC_GETTIMELEFT, &v, "WDIOC_GETTIMELEFT");
		printf("time left %d s\n", v);
		v = WDIOS_DISABLECARD;
		xioctl(fd, WDIOC_SETOPTIONS, &v, "WDIOC_SETOPTIONS");
		printf("WDIOS_DISABLECARD done\n");
		close(fd);
	} else if (!strcmp(argv[1], "noclose")) {
		if (write(fd, "x", 1) != 1)	/* any write is a ping */
			perror("write");
		close(fd);
		printf("closed without magic character\n");
	} else {
		fprintf(stderr, "unknown command %s\n", argv[1]);
		return 2;
	}
	return 0;
}
