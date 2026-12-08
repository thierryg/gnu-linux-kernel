/* SPDX-License-Identifier: GPL-2.0 */
/*
 * tev_demo_trace.h - a custom trace event, "tev_demo:tev_tick".
 * The header is read several times by <trace/define_trace.h>
 * (TRACE_HEADER_MULTI_READ), each time with TRACE_EVENT() redefined to
 * generate a different piece: struct, ring-buffer writer, print
 * function, format file, registration.
 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM tev_demo

#if !defined(_TEV_DEMO_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TEV_DEMO_TRACE_H

#include <linux/tracepoint.h>

TRACE_EVENT(tev_tick,

	/* the prototype of trace_tev_tick() */
	TP_PROTO(unsigned int seq, const char *phase, u64 work_ns),

	TP_ARGS(seq, phase, work_ns),

	/* the record stored in the ring buffer */
	TP_STRUCT__entry(
		__field(unsigned int,	seq)
		__string(phase,		phase)
		__field(u64,		work_ns)
	),

	/* how to fill it (runs only when the event is enabled) */
	TP_fast_assign(
		__entry->seq = seq;
		__assign_str(phase);
		__entry->work_ns = work_ns;
	),

	/* how to print it when the trace file is read */
	TP_printk("seq=%u phase=%s work_ns=%llu",
		  __entry->seq, __get_str(phase),
		  (unsigned long long)__entry->work_ns)
);

#endif /* _TEV_DEMO_TRACE_H */

/* This part must be outside the include guard */
#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE tev_demo_trace
#include <trace/define_trace.h>
