// SPDX-License-Identifier: BSD-3-Clause
/*
 * pcmtest.c - drive an ALSA card with the raw kernel ioctls (what
 * alsa-lib/tinyalsa do underneath), no library needed.
 *
 *   pcmtest CARD VOLUME
 *
 * 1. control device: SNDRV_CTL_IOCTL_CARD_INFO, ELEM_LIST, ELEM_WRITE/READ
 *    ("Capture Volume" := VOLUME)
 * 2. playback: HW_PARAMS, SW_PARAMS, PREPARE, WRITEI_FRAMES x N, DRAIN
 *    (a square wave of amplitude 12345)
 * 3. capture:  HW_PARAMS, SW_PARAMS, PREPARE, START, READI_FRAMES
 *    (prints the min/max sample and the first samples)
 * 4. an unsupported rate (96 kHz): HW_PARAMS must fail with EINVAL
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>

#define RATE		48000
#define CHANNELS	2
#define PERIOD		1024	/* frames */
#define PERIODS		4

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* hw_params helpers: a mask is a bit set, an interval a [min,max] range. */
static struct snd_mask *mask(struct snd_pcm_hw_params *p, int n)
{
	return &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];
}

static struct snd_interval *interval(struct snd_pcm_hw_params *p, int n)
{
	return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

static void set_mask(struct snd_pcm_hw_params *p, int n, unsigned int bit)
{
	struct snd_mask *m = mask(p, n);

	memset(m, 0, sizeof(*m));
	m->bits[bit >> 5] = 1U << (bit & 31);
}

static void set_int(struct snd_pcm_hw_params *p, int n, unsigned int val)
{
	struct snd_interval *i = interval(p, n);

	i->min = i->max = val;
	i->integer = 1;
}

/* Start from "anything goes", then pin each parameter we care about. */
static void init_params(struct snd_pcm_hw_params *p)
{
	int n;

	memset(p, 0, sizeof(*p));
	for (n = SNDRV_PCM_HW_PARAM_FIRST_MASK;
	     n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
		memset(mask(p, n), 0xff, sizeof(struct snd_mask));
	for (n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL;
	     n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++)
		interval(p, n)->max = UINT_MAX;
	p->rmask = ~0U;
	p->info = ~0U;
	set_mask(p, SNDRV_PCM_HW_PARAM_ACCESS,
		 SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	set_mask(p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	set_mask(p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	set_int(p, SNDRV_PCM_HW_PARAM_CHANNELS, CHANNELS);
	set_int(p, SNDRV_PCM_HW_PARAM_RATE, RATE);
	set_int(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, PERIOD);
	set_int(p, SNDRV_PCM_HW_PARAM_PERIODS, PERIODS);
}

static int open_pcm(int card, char dir)
{
	struct snd_pcm_hw_params hw;
	struct snd_pcm_sw_params sw;
	struct snd_pcm_info info;
	char path[64];
	int fd;

	snprintf(path, sizeof(path), "/dev/snd/pcmC%dD0%c", card, dir);
	fd = open(path, O_RDWR);
	if (fd < 0)
		die(path);
	if (ioctl(fd, SNDRV_PCM_IOCTL_INFO, &info) < 0)
		die("PCM_IOCTL_INFO");
	printf("%s: id \"%s\" name \"%s\" subdevices %u\n", path, info.id,
	       info.name, info.subdevices_count);

	init_params(&hw);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0)
		die("PCM_IOCTL_HW_PARAMS");
	printf("  hw_params: rate %u channels %u period %u buffer %u frames\n",
	       interval(&hw, SNDRV_PCM_HW_PARAM_RATE)->min,
	       interval(&hw, SNDRV_PCM_HW_PARAM_CHANNELS)->min,
	       interval(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min,
	       interval(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min);

	memset(&sw, 0, sizeof(sw));
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = PERIOD;
	sw.start_threshold = dir == 'p' ? PERIOD * 2 : 1;
	sw.stop_threshold = PERIOD * PERIODS;
	if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0)
		die("PCM_IOCTL_SW_PARAMS");
	if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
		die("PCM_IOCTL_PREPARE");
	return fd;
}

static void control(int card, int volume)
{
	struct snd_ctl_card_info ci;
	struct snd_ctl_elem_list list;
	struct snd_ctl_elem_id ids[8];
	struct snd_ctl_elem_value val;
	char path[64];
	unsigned int i;
	int fd;

	snprintf(path, sizeof(path), "/dev/snd/controlC%d", card);
	fd = open(path, O_RDWR);
	if (fd < 0)
		die(path);
	if (ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci) < 0)
		die("CTL_IOCTL_CARD_INFO");
	printf("card %d: driver \"%s\" name \"%s\" mixer \"%s\"\n", ci.card,
	       ci.driver, ci.name, ci.mixername);

	memset(&list, 0, sizeof(list));
	list.space = 8;
	list.pids = ids;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &list) < 0)
		die("CTL_IOCTL_ELEM_LIST");
	for (i = 0; i < list.used; i++)
		printf("  control numid=%u iface=%u name=\"%s\"\n",
		       ids[i].numid, ids[i].iface, ids[i].name);

	memset(&val, 0, sizeof(val));
	val.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
	strcpy((char *)val.id.name, "Capture Volume");
	val.value.integer.value[0] = volume;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &val) < 0)
		die("CTL_IOCTL_ELEM_WRITE");
	val.value.integer.value[0] = -1;
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &val) < 0)
		die("CTL_IOCTL_ELEM_READ");
	printf("  \"Capture Volume\" = %ld\n", val.value.integer.value[0]);
	close(fd);
}

static void playback(int card)
{
	static int16_t buf[PERIOD * CHANNELS];
	struct snd_xferi x;
	int fd, n, i;

	for (i = 0; i < PERIOD * CHANNELS; i++)	/* 375 Hz square wave */
		buf[i] = ((i / CHANNELS) / 64) & 1 ? 12345 : -12345;

	fd = open_pcm(card, 'p');
	for (n = 0; n < 8; n++) {
		x.buf = buf;
		x.frames = PERIOD;
		x.result = 0;
		if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0)
			die("PCM_IOCTL_WRITEI_FRAMES");
	}
	if (ioctl(fd, SNDRV_PCM_IOCTL_DRAIN) < 0)
		die("PCM_IOCTL_DRAIN");
	printf("  played 8 periods (%d frames)\n", 8 * PERIOD);
	close(fd);
}

static void capture(int card)
{
	static int16_t buf[PERIOD * CHANNELS];
	struct snd_xferi x;
	int fd, i, min = 0, max = 0;

	fd = open_pcm(card, 'c');
	if (ioctl(fd, SNDRV_PCM_IOCTL_START) < 0)
		die("PCM_IOCTL_START");
	x.buf = buf;
	x.frames = PERIOD;
	x.result = 0;
	if (ioctl(fd, SNDRV_PCM_IOCTL_READI_FRAMES, &x) < 0)
		die("PCM_IOCTL_READI_FRAMES");
	for (i = 0; i < PERIOD * CHANNELS; i++) {
		if (buf[i] < min)
			min = buf[i];
		if (buf[i] > max)
			max = buf[i];
	}
	printf("  captured %ld frames: min %d max %d, first frames:",
	       (long)x.result, min, max);
	for (i = 0; i < 6; i++)
		printf(" %d", buf[i * CHANNELS]);
	printf("\n");
	if (ioctl(fd, SNDRV_PCM_IOCTL_DROP) < 0)
		die("PCM_IOCTL_DROP");
	close(fd);
}

/* 96 kHz is outside rate_min..rate_max: hw_params refinement must fail. */
static void refused(int card)
{
	struct snd_pcm_hw_params hw;
	char path[64];
	int fd;

	snprintf(path, sizeof(path), "/dev/snd/pcmC%dD0p", card);
	fd = open(path, O_RDWR);
	if (fd < 0)
		die(path);
	init_params(&hw);
	set_int(&hw, SNDRV_PCM_HW_PARAM_RATE, 96000);
	if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) == 0) {
		fprintf(stderr, "96000 Hz accepted?\n");
		exit(1);
	}
	printf("HW_PARAMS 96000 Hz: %s (refused, as expected)\n",
	       strerror(errno));
	close(fd);
}

int main(int argc, char **argv)
{
	int card, vol;

	if (argc != 3) {
		fprintf(stderr, "usage: %s CARD VOLUME\n", argv[0]);
		return 2;
	}
	card = atoi(argv[1]);
	vol = atoi(argv[2]);
	control(card, vol);
	playback(card);
	capture(card);
	refused(card);
	return 0;
}
