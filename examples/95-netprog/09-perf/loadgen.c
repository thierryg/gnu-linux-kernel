// SPDX-License-Identifier: BSD-3-Clause
/*
 * loadgen.c - closed-loop TCP echo load generator.
 *   loadgen HOST PORT CONNS SECONDS SIZE
 * CONNS threads, one connection each, TCP_NODELAY; each thread sends SIZE
 * bytes, waits for the SIZE-byte echo, records the round-trip time, repeats
 * for SECONDS (after 0.5 s of warm-up that is not counted). Prints the total
 * request rate and latency percentiles over every request of every thread.
 */
#define _GNU_SOURCE
#include <netinet/tcp.h>
#include <pthread.h>
#include <time.h>
#include "../common/netutil.h"

struct worker {
	pthread_t th;
	unsigned int *lat;	/* round-trip times in microseconds */
	size_t n, cap;
	int errors;
};

static struct sockaddr_in addr;
static size_t size;
static double t_start, t_end;	/* measurement window */

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void *run(void *arg)
{
	struct worker *w = arg;
	char *buf = malloc(size), *in = malloc(size);
	int one = 1, fd = socket(AF_INET, SOCK_STREAM, 0);

	memset(buf, 'q', size);
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr))) {
		w->errors++;
		return NULL;
	}
	for (;;) {
		double t0 = now(), t1;
		size_t got = 0;

		if (t0 >= t_end)
			break;
		if (write_all(fd, buf, size)) {
			w->errors++;
			break;
		}
		while (got < size) {	/* the echo may come back in pieces */
			ssize_t r = read(fd, in + got, size - got);

			if (r <= 0) {
				w->errors++;
				goto out;
			}
			got += (size_t)r;
		}
		t1 = now();
		if (t0 < t_start)
			continue;	/* warm-up */
		if (w->n == w->cap) {
			w->cap = w->cap ? w->cap * 2 : 65536;
			w->lat = realloc(w->lat, w->cap * sizeof(*w->lat));
		}
		w->lat[w->n++] = (unsigned int)((t1 - t0) * 1e6);
	}
out:
	close(fd);
	free(buf);
	free(in);
	return NULL;
}

static int cmp(const void *a, const void *b)
{
	unsigned int x = *(const unsigned int *)a, y = *(const unsigned int *)b;

	return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
	struct worker *w;
	unsigned int *all;
	size_t total = 0, k = 0;
	int conns, errors = 0;
	double secs;

	if (argc != 6) {
		fprintf(stderr, "usage: loadgen HOST PORT CONNS SECONDS SIZE\n");
		return 2;
	}
	addr.sin_family = AF_INET;
	addr.sin_port = htons((uint16_t)atoi(argv[2]));
	inet_pton(AF_INET, argv[1], &addr.sin_addr);
	conns = atoi(argv[3]);
	secs = atof(argv[4]);
	size = (size_t)atol(argv[5]);
	t_start = now() + 0.5;
	t_end = t_start + secs;
	w = calloc((size_t)conns, sizeof(*w));
	for (int i = 0; i < conns; i++)
		pthread_create(&w[i].th, NULL, run, &w[i]);
	for (int i = 0; i < conns; i++) {
		pthread_join(w[i].th, NULL);
		total += w[i].n;
		errors += w[i].errors;
	}
	all = malloc((total ? total : 1) * sizeof(*all));
	for (int i = 0; i < conns; i++) {
		memcpy(all + k, w[i].lat, w[i].n * sizeof(*all));
		k += w[i].n;
	}
	qsort(all, total, sizeof(*all), cmp);
#define P(q) (total ? all[(size_t)((double)(total - 1) * (q))] : 0)
	printf("%9.0f req/s  p50 %5u us  p90 %5u us  p99 %5u us  p99.9 %6u us  "
	       "max %6u us  errors %d\n", (double)total / secs, P(0.50), P(0.90),
	       P(0.99), P(0.999), total ? all[total - 1] : 0, errors);
	return 0;
}
