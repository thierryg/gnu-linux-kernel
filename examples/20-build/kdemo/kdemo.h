/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KDEMO_H
#define KDEMO_H

#ifdef CONFIG_KDEMO_STATS
void kdemo_stats_inc(void);
unsigned long kdemo_stats_get(void);
#else
static inline void kdemo_stats_inc(void) { }
static inline unsigned long kdemo_stats_get(void) { return 0; }
#endif

#endif /* KDEMO_H */
