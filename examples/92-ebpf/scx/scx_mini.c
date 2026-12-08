// SPDX-License-Identifier: BSD-3-Clause
/* scx_mini.c - load the scx_mini BPF scheduler, print its counters every second,
 * unload on SIGINT/SIGTERM or after SECONDS.
 * usage: scx_mini [SECONDS [stall]]   (stall: broken on purpose, see scx_mini.bpf.c)
 * The SCX_OPS_* macros of the kernel's
 * tools/sched_ext/include/scx/common.h handle open/load/attach and kernel-version
 * compatibility; the struct_ops link attach is what switches tasks to SCHED_EXT.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <bpf/bpf.h>
#include <scx/common.h>
#include "scx_mini.skel.h"

static volatile int exit_req;

static void on_sig(int sig) { (void)sig; exit_req = 1; }

int main(int argc, char **argv)
{
	struct scx_mini *skel;
	struct bpf_link *link;
	int secs = argc > 1 ? atoi(argv[1]) : 5, i;

	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);
	skel = SCX_OPS_OPEN(mini_ops, scx_mini);
	if (argc > 2 && !strcmp(argv[2], "stall")) {
		skel->rodata->stall = true;
		skel->struct_ops.mini_ops->timeout_ms = 3000;	/* watchdog: 3 s */
	}
	SCX_OPS_LOAD(skel, mini_ops, scx_mini, uei);
	link = SCX_OPS_ATTACH(skel, mini_ops, scx_mini);
	for (i = 0; i < secs && !exit_req && !UEI_EXITED(skel, uei); i++) {
		sleep(1);
		printf("t=%ds local=%llu queued=%llu dispatched=%llu\n", i + 1,
		       (unsigned long long)skel->bss->nr_local,
		       (unsigned long long)skel->bss->nr_queued,
		       (unsigned long long)skel->bss->nr_dispatched);
		fflush(stdout);
	}
	bpf_link__destroy(link);		/* detach: tasks go back to EEVDF */
	UEI_REPORT(skel, uei);
	scx_mini__destroy(skel);
	return 0;
}
