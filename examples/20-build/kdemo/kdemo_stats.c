// SPDX-License-Identifier: GPL-2.0
/* kdemo_stats.c - only built when CONFIG_KDEMO_STATS=y (see Makefile) */
#include <linux/atomic.h>
#include "kdemo.h"

static atomic_long_t kdemo_reads = ATOMIC_LONG_INIT(0);

void kdemo_stats_inc(void)
{
	atomic_long_inc(&kdemo_reads);
}

unsigned long kdemo_stats_get(void)
{
	return atomic_long_read(&kdemo_reads);
}
