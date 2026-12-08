// SPDX-License-Identifier: BSD-3-Clause
/* execsnoop.c - user-space loader: open/load/attach the skeleton, poll the ring buffer.
 * usage: execsnoop [-p PPID] [-d SECONDS]
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include "execsnoop.h"
#include "execsnoop.skel.h"

static volatile sig_atomic_t stop;
static unsigned long long t0;

static void on_sig(int sig) { (void)sig; stop = 1; }

static int handle_event(void *ctx, void *data, size_t len)
{
	const struct event *e = data;

	(void)ctx; (void)len;
	if (!t0)
		t0 = e->ts_ns;
	printf("%-8.3f %-7d %-7d %-5u %-16s %s\n", (e->ts_ns - t0) / 1e9,
	       e->pid, e->ppid, e->uid, e->comm, e->filename);
	return 0;
}

int main(int argc, char **argv)
{
	struct execsnoop_bpf *skel;
	struct ring_buffer *rb = NULL;
	int opt, ppid = 0, secs = 0, err;
	time_t end;

	while ((opt = getopt(argc, argv, "p:d:")) != -1) {
		if (opt == 'p') ppid = atoi(optarg);
		else if (opt == 'd') secs = atoi(optarg);
		else { fprintf(stderr, "usage: %s [-p PPID] [-d SECS]\n", argv[0]); return 1; }
	}
	skel = execsnoop_bpf__open();		/* parse ELF, prepare maps/programs */
	if (!skel) { perror("open"); return 1; }
	skel->rodata->target_ppid = ppid;	/* patch a const before load */
	err = execsnoop_bpf__load(skel);	/* CO-RE relocation + verifier + JIT */
	if (err) { fprintf(stderr, "load: %d\n", err); goto out; }
	err = execsnoop_bpf__attach(skel);	/* create the BPF links */
	if (err) { fprintf(stderr, "attach: %d\n", err); goto out; }
	rb = ring_buffer__new(bpf_map__fd(skel->maps.events), handle_event, NULL, NULL);
	if (!rb) { err = -errno; goto out; }
	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);
	printf("%-8s %-7s %-7s %-5s %-16s %s\n", "TIME(s)", "PID", "PPID", "UID", "COMM",
	       "FILENAME");
	fflush(stdout);
	end = time(NULL) + secs;
	while (!stop && (!secs || time(NULL) < end)) {
		err = ring_buffer__poll(rb, 100 /* ms */);
		if (err < 0 && err != -EINTR)
			break;
		fflush(stdout);
	}
	err = 0;
out:
	ring_buffer__free(rb);
	execsnoop_bpf__destroy(skel);	/* detach + free everything */
	return err ? 1 : 0;
}
