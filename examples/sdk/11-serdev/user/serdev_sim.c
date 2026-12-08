// SPDX-License-Identifier: BSD-3-Clause
/*
 * serdev_sim.c - the "sensor" at the far end of the cable: answers the line
 * protocol of sdkserdev.c on a tty, for a given number of seconds.
 *
 *   serdev_sim /dev/ttySDK0 SECONDS
 */
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	char line[128], c;
	struct termios t;
	struct pollfd p;
	size_t len = 0;
	time_t end;
	int fd, temp = 215;

	if (argc < 3) {
		fprintf(stderr, "usage: %s TTY SECONDS\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDWR | O_NOCTTY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	tcgetattr(fd, &t);
	cfmakeraw(&t);
	t.c_cflag |= CLOCAL | CREAD;
	cfsetspeed(&t, B115200);
	tcsetattr(fd, TCSANOW, &t);
	end = time(NULL) + atoi(argv[2]);
	p.fd = fd;
	p.events = POLLIN;
	while (time(NULL) < end) {
		if (poll(&p, 1, 100) != 1 || read(fd, &c, 1) != 1)
			continue;
		if (c != '\n') {
			if (len < sizeof(line) - 1)
				line[len++] = c;
			continue;
		}
		line[len] = 0;
		len = 0;
		fprintf(stderr, "sim: got \"%s\"\n", line);
		if (!strcmp(line, "ID?"))
			dprintf(fd, "SDKSENSOR 1.0\r\n");
		else if (!strcmp(line, "T?"))
			dprintf(fd, "T=%d.%d\r\n", temp / 10, temp % 10), temp++;
		else
			dprintf(fd, "ERR\r\n");
	}
	close(fd);
	return 0;
}
