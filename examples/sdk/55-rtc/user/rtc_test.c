// SPDX-License-Identifier: BSD-3-Clause
/*
 * rtc_test.c - exercise an RTC through /dev/rtcN.
 *
 *   rtc_test /dev/rtcN
 *
 * RTC_PARAM_GET(RTC_PARAM_FEATURES) -> feature bits of the driver
 * RTC_RD_TIME / RTC_SET_TIME        -> read, set, read back the time
 * RTC_WKALM_SET + read()            -> alarm 2 s ahead, block until it fires
 * RTC_UIE_ON + read() x2            -> two update (1 Hz) interrupts
 * read() returns an unsigned long: low byte = flags (RTC_AF, RTC_UF,
 * RTC_PF, RTC_IRQF), upper bytes = number of interrupts since last read.
 */
#include <fcntl.h>
#include <linux/rtc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

static void xioctl(int fd, unsigned long req, void *arg, const char *name)
{
	if (ioctl(fd, req, arg) < 0) {
		perror(name);
		exit(1);
	}
}

static void print_tm(const char *what, const struct rtc_time *tm)
{
	printf("%s %04d-%02d-%02d %02d:%02d:%02d\n", what, tm->tm_year + 1900,
	       tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min,
	       tm->tm_sec);
}

static void wait_irq(int fd, const char *what)
{
	unsigned long data;

	if (read(fd, &data, sizeof(data)) != sizeof(data)) {
		perror("read");
		exit(1);
	}
	printf("%s: data 0x%lx (count %lu,%s%s%s)\n", what, data, data >> 8,
	       data & RTC_AF ? " AF" : "", data & RTC_UF ? " UF" : "",
	       data & RTC_PF ? " PF" : "");
}

int main(int argc, char **argv)
{
	struct rtc_param param = { .param = RTC_PARAM_FEATURES };
	struct rtc_wkalrm alarm;
	struct rtc_time tm;
	struct tm utc;
	time_t t;
	int fd;

	if (argc != 2) {
		fprintf(stderr, "usage: %s /dev/rtcN\n", argv[0]);
		return 2;
	}
	fd = open(argv[1], O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}

	xioctl(fd, RTC_PARAM_GET, &param, "RTC_PARAM_GET");
	printf("features 0x%llx:%s%s%s\n", (unsigned long long)param.uvalue,
	       param.uvalue & (1 << RTC_FEATURE_ALARM) ? " ALARM" : "",
	       param.uvalue & (1 << RTC_FEATURE_UPDATE_INTERRUPT) ? " UIE" : "",
	       param.uvalue & (1 << RTC_FEATURE_CORRECTION) ? " CORRECTION" : "");

	xioctl(fd, RTC_RD_TIME, &tm, "RTC_RD_TIME");
	print_tm("time  ", &tm);

	/* Set a fixed, recognizable date: 2030-01-01 12:00:00 UTC. */
	memset(&tm, 0, sizeof(tm));
	tm.tm_year = 2030 - 1900;
	tm.tm_mday = 1;
	tm.tm_hour = 12;
	xioctl(fd, RTC_SET_TIME, &tm, "RTC_SET_TIME");
	xioctl(fd, RTC_RD_TIME, &tm, "RTC_RD_TIME");
	print_tm("set to", &tm);

	/*
	 * Alarm 2 seconds from the RTC's "now", computed in UTC. struct
	 * rtc_time has the first 9 fields of struct tm, but struct tm is
	 * larger: never cast one into the other, copy the fields.
	 */
	memset(&utc, 0, sizeof(utc));
	utc.tm_year = tm.tm_year;
	utc.tm_mon = tm.tm_mon;
	utc.tm_mday = tm.tm_mday;
	utc.tm_hour = tm.tm_hour;
	utc.tm_min = tm.tm_min;
	utc.tm_sec = tm.tm_sec;
	t = timegm(&utc) + 2;
	gmtime_r(&t, &utc);
	memset(&alarm, 0, sizeof(alarm));
	alarm.time.tm_year = utc.tm_year;
	alarm.time.tm_mon = utc.tm_mon;
	alarm.time.tm_mday = utc.tm_mday;
	alarm.time.tm_hour = utc.tm_hour;
	alarm.time.tm_min = utc.tm_min;
	alarm.time.tm_sec = utc.tm_sec;
	alarm.enabled = 1;
	xioctl(fd, RTC_WKALM_SET, &alarm, "RTC_WKALM_SET");
	print_tm("alarm ", &alarm.time);
	wait_irq(fd, "alarm irq");
	xioctl(fd, RTC_RD_TIME, &tm, "RTC_RD_TIME");
	print_tm("now   ", &tm);
	xioctl(fd, RTC_WKALM_RD, &alarm, "RTC_WKALM_RD");
	printf("alarm enabled %d pending %d\n", alarm.enabled, alarm.pending);

	/* Update interrupts: once per second, at each seconds rollover. */
	xioctl(fd, RTC_UIE_ON, NULL, "RTC_UIE_ON");
	wait_irq(fd, "update irq 1");
	wait_irq(fd, "update irq 2");
	xioctl(fd, RTC_UIE_OFF, NULL, "RTC_UIE_OFF");

	close(fd);
	return 0;
}
