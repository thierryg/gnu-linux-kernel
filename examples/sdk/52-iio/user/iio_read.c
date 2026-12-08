// SPDX-License-Identifier: BSD-3-Clause
/*
 * iio_read.c - read scans from an IIO buffer (a small iio_generic_buffer).
 *
 *   iio_read /sys/bus/iio/devices/iio:deviceN COUNT
 *
 * The buffer must already be enabled (buffer0/enable = 1). The program
 * rebuilds the scan layout from the sysfs ABI, like libiio does:
 *   scan_elements/<chan>_en     1 if the channel is in the scan
 *   scan_elements/<chan>_index  order in the scan
 *   scan_elements/<chan>_type   [be|le]:[s|u]bits/storagebits>>shift
 * Each element is aligned to its own storage size; the scan size is
 * rounded up to the largest element. Values are printed raw and scaled
 * with <chan>_scale or the type-shared in_<type>_scale (and _offset).
 */
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct chan {
	char name[64];
	int index, bytes, bits, shift, is_signed;
	double scale, offset;
	int offs;		/* byte offset in the scan */
};

static int read_str(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	if (!f)
		return -1;
	if (!fgets(buf, len, f)) {
		fclose(f);
		return -1;
	}
	fclose(f);
	buf[strcspn(buf, "\n")] = '\0';
	return 0;
}

/* <dev>/<name>_<what>, falling back to the type-shared attribute. */
static double read_info(const char *dev, const char *name, const char *what,
			double dflt)
{
	char path[512], type[64], buf[64], *p;

	snprintf(path, sizeof(path), "%s/%s_%s", dev, name, what);
	if (!read_str(path, buf, sizeof(buf)))
		return atof(buf);
	/* in_accel_x -> in_accel */
	snprintf(type, sizeof(type), "%s", name);
	p = strrchr(type, '_');
	if (p && p != strchr(type, '_')) {
		*p = '\0';
		snprintf(path, sizeof(path), "%s/%s_%s", dev, type, what);
		if (!read_str(path, buf, sizeof(buf)))
			return atof(buf);
	}
	return dflt;
}

static int cmp(const void *a, const void *b)
{
	return ((const struct chan *)a)->index - ((const struct chan *)b)->index;
}

int main(int argc, char **argv)
{
	struct chan ch[16];
	char path[512], buf[64], node[64];
	int n = 0, i, s, count, fd, scan_bytes = 0, maxb = 1;
	unsigned char scan[256];
	struct dirent *de;
	DIR *d;

	if (argc != 3) {
		fprintf(stderr, "usage: %s /sys/bus/iio/devices/iio:deviceN COUNT\n",
			argv[0]);
		return 2;
	}
	count = atoi(argv[2]);
	snprintf(path, sizeof(path), "%s/scan_elements", argv[1]);
	d = opendir(path);
	if (!d) {
		perror(path);
		return 1;
	}
	while ((de = readdir(d)) && n < 16) {
		size_t l = strlen(de->d_name);
		char sign, endian[3];

		if (l < 4 || strcmp(de->d_name + l - 3, "_en"))
			continue;
		snprintf(path, sizeof(path), "%s/scan_elements/%s", argv[1],
			 de->d_name);
		if (read_str(path, buf, sizeof(buf)) || atoi(buf) != 1)
			continue;
		memset(&ch[n], 0, sizeof(ch[n]));
		snprintf(ch[n].name, sizeof(ch[n].name), "%.*s", (int)(l - 3),
			 de->d_name);
		snprintf(path, sizeof(path), "%s/scan_elements/%s_index",
			 argv[1], ch[n].name);
		read_str(path, buf, sizeof(buf));
		ch[n].index = atoi(buf);
		snprintf(path, sizeof(path), "%s/scan_elements/%s_type",
			 argv[1], ch[n].name);
		read_str(path, buf, sizeof(buf));
		if (sscanf(buf, "%2[a-z]:%c%d/%d>>%d", endian, &sign,
			   &ch[n].bits, &ch[n].bytes, &ch[n].shift) != 5) {
			fprintf(stderr, "bad type %s\n", buf);
			return 1;
		}
		ch[n].is_signed = sign == 's';
		ch[n].bytes /= 8;
		ch[n].scale = read_info(argv[1], ch[n].name, "scale", 1.0);
		ch[n].offset = read_info(argv[1], ch[n].name, "offset", 0.0);
		n++;
	}
	closedir(d);
	qsort(ch, n, sizeof(ch[0]), cmp);
	for (i = 0; i < n; i++) {
		printf("%-14s index %d %s%d/%d>>%d\n", ch[i].name, ch[i].index,
		       ch[i].is_signed ? "s" : "u", ch[i].bits, ch[i].bytes * 8,
		       ch[i].shift);
		scan_bytes = (scan_bytes + ch[i].bytes - 1) / ch[i].bytes * ch[i].bytes;
		ch[i].offs = scan_bytes;
		scan_bytes += ch[i].bytes;
		if (ch[i].bytes > maxb)
			maxb = ch[i].bytes;
	}
	scan_bytes = (scan_bytes + maxb - 1) / maxb * maxb;
	printf("scan: %d channels, %d bytes\n", n, scan_bytes);

	snprintf(node, sizeof(node), "/dev/%s", strrchr(argv[1], '/') + 1);
	fd = open(node, O_RDONLY);
	if (fd < 0) {
		perror(node);
		return 1;
	}
	for (s = 0; s < count; s++) {
		struct pollfd pfd = { .fd = fd, .events = POLLIN };

		if (poll(&pfd, 1, 5000) <= 0) {
			fprintf(stderr, "timeout\n");
			return 1;
		}
		if (read(fd, scan, scan_bytes) != scan_bytes) {
			perror("read");
			return 1;
		}
		printf("scan %d:", s);
		for (i = 0; i < n; i++) {
			int64_t v;

			if (ch[i].bytes == 8) {
				memcpy(&v, scan + ch[i].offs, 8);
				printf(" ts=%lld", (long long)v);
				continue;
			}
			if (ch[i].bytes == 2) {
				int16_t r;

				memcpy(&r, scan + ch[i].offs, 2);
				v = ch[i].is_signed ? r : (uint16_t)r;
			} else {
				int32_t r;

				memcpy(&r, scan + ch[i].offs, 4);
				v = ch[i].is_signed ? (int64_t)r : (int64_t)(uint32_t)r;
			}
			v >>= ch[i].shift;
			printf(" %s=%lld(%.3f)", ch[i].name + 3, (long long)v,
			       (v + ch[i].offset) * ch[i].scale);
		}
		printf("\n");
	}
	close(fd);
	return 0;
}
