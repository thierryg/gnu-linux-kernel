// SPDX-License-Identifier: BSD-3-Clause
/*
 * pwm_cdev.c - drive one PWM channel through /dev/pwmchipN (PWM_IOCTL_*).
 *
 *   pwm_cdev /dev/pwmchipN CHANNEL PERIOD_NS DUTY_NS OFFSET_NS
 *
 * PWM_IOCTL_REQUEST       reserve the channel (fails if a kernel consumer
 *                         or sysfs export holds it)
 * PWM_IOCTL_ROUNDWF       ask what the hardware would do with a waveform
 * PWM_IOCTL_SETROUNDEDWF  apply it, rounded
 * PWM_IOCTL_GETWF         read back what is programmed
 * PWM_IOCTL_SETEXACTWF    apply only if exactly representable (-EDOM)
 * PWM_IOCTL_FREE          release the channel (also done by close())
 */
#include <errno.h>
#include <fcntl.h>
#if __has_include(<linux/pwm.h>)
#include <linux/pwm.h>
#else
/*
 * Debian 13's linux-libc-dev (6.12) predates the PWM character device:
 * copy of include/uapi/linux/pwm.h from 7.3.
 */
#include <linux/ioctl.h>
#include <linux/types.h>
struct pwmchip_waveform {
	__u32 hwpwm;
	__u32 __pad;
	__u64 period_length_ns;
	__u64 duty_length_ns;
	__u64 duty_offset_ns;
};
#define PWM_IOCTL_REQUEST	_IO(0x75, 1)
#define PWM_IOCTL_FREE		_IO(0x75, 2)
#define PWM_IOCTL_ROUNDWF	_IOWR(0x75, 3, struct pwmchip_waveform)
#define PWM_IOCTL_GETWF		_IOWR(0x75, 4, struct pwmchip_waveform)
#define PWM_IOCTL_SETROUNDEDWF	_IOW(0x75, 5, struct pwmchip_waveform)
#define PWM_IOCTL_SETEXACTWF	_IOW(0x75, 6, struct pwmchip_waveform)
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void show(const char *what, const struct pwmchip_waveform *wf)
{
	printf("%-14s period %llu ns duty %llu ns offset %llu ns\n", what,
	       (unsigned long long)wf->period_length_ns,
	       (unsigned long long)wf->duty_length_ns,
	       (unsigned long long)wf->duty_offset_ns);
}

int main(int argc, char **argv)
{
	struct pwmchip_waveform wf, req;
	unsigned int ch;
	int fd;

	if (argc != 6) {
		fprintf(stderr, "usage: %s /dev/pwmchipN CH PERIOD DUTY OFFSET\n",
			argv[0]);
		return 2;
	}
	ch = strtoul(argv[2], NULL, 0);
	memset(&req, 0, sizeof(req));
	req.hwpwm = ch;
	req.period_length_ns = strtoull(argv[3], NULL, 0);
	req.duty_length_ns = strtoull(argv[4], NULL, 0);
	req.duty_offset_ns = strtoull(argv[5], NULL, 0);

	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (ioctl(fd, PWM_IOCTL_REQUEST, ch) < 0) {
		perror("PWM_IOCTL_REQUEST");
		return 1;
	}
	show("requested", &req);

	wf = req;
	if (ioctl(fd, PWM_IOCTL_ROUNDWF, &wf) < 0) {
		perror("PWM_IOCTL_ROUNDWF");
		return 1;
	}
	show("rounded", &wf);

	wf = req;
	if (ioctl(fd, PWM_IOCTL_SETEXACTWF, &wf) < 0)
		printf("%-14s %s\n", "set exact", strerror(errno));
	else
		printf("%-14s ok\n", "set exact");

	wf = req;
	if (ioctl(fd, PWM_IOCTL_SETROUNDEDWF, &wf) < 0) {
		perror("PWM_IOCTL_SETROUNDEDWF");
		return 1;
	}
	memset(&wf, 0, sizeof(wf));
	wf.hwpwm = ch;
	if (ioctl(fd, PWM_IOCTL_GETWF, &wf) < 0) {
		perror("PWM_IOCTL_GETWF");
		return 1;
	}
	show("programmed", &wf);

	if (ioctl(fd, PWM_IOCTL_FREE, ch) < 0)
		perror("PWM_IOCTL_FREE");
	close(fd);
	return 0;
}
