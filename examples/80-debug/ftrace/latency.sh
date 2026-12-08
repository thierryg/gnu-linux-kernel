#!/bin/sh
# latency.sh - the latency tracers: irqsoff, preemptoff, preemptirqsoff,
# wakeup, wakeup_rt, wakeup_dl, hwlat, osnoise, timerlat; then rtla.
# Each keeps only the worst case seen (tracing_max_latency) and its trace.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
D=$(cd "$(dirname "$0")/.." && pwd)
. "$D/ftrace/lib.sh"
reset_ftrace
run cat $T/available_tracers
load() { dd if=/dev/zero of=/dev/null bs=1M count=300 2>/dev/null; \
	 ls -R /usr/lib > /dev/null 2>&1 || true; }

for tr in irqsoff preemptoff preemptirqsoff; do
	grep -qw $tr $T/available_tracers || { echo "($tr: not built)"; continue; }
	echo "== $tr"
	w "echo 0 > $T/tracing_max_latency"
	w "echo $tr > $T/current_tracer"
	load
	w "echo 0 > $T/tracing_on"
	run cat $T/tracing_max_latency
	# irqsoff: header and the start of the trace; the others: header only
	if [ $tr = irqsoff ]; then sed -n '1,36p' $T/trace; else sed -n '1,11p' $T/trace; fi
	reset_ftrace
done

echo "== wakeup_rt: wake-up to run latency of the highest-priority RT task"
w "echo 0 > $T/tracing_max_latency"
w "echo wakeup_rt > $T/current_tracer"
run cyclictest -q -m -p 80 -i 1000 -l 1000 -t 1
w "echo 0 > $T/tracing_on"
run cat $T/tracing_max_latency
sed -n '1,30p' $T/trace
reset_ftrace

if grep -qw hwlat $T/available_tracers; then
	echo "== hwlat: time stolen by the hardware/hypervisor (SMIs, vCPU preemption)"
	w "echo hwlat > $T/current_tracer"
	run cat $T/hwlat_detector/width $T/hwlat_detector/window
	sleep 3
	w "echo 0 > $T/tracing_on"
	run cat $T/tracing_max_latency
	body | head -5
	reset_ftrace
fi

if grep -qw osnoise $T/available_tracers; then
	echo "== osnoise: noise seen by a busy-looping thread per CPU"
	w "echo osnoise > $T/current_tracer"
	sleep 2
	w "echo 0 > $T/tracing_on"
	sed -n '1,14p' $T/trace
	reset_ftrace
	echo "== timerlat: timer IRQ and thread wake-up latency per CPU"
	w "echo timerlat > $T/current_tracer"
	sleep 1
	w "echo 0 > $T/tracing_on"
	sed -n '1,16p' $T/trace | cut -c1-110
	reset_ftrace
fi

if command -v rtla > /dev/null; then
	echo "== rtla (tools/tracing/rtla): the same tracers, summarized"
	run rtla osnoise top -d 3s -q
	run rtla timerlat top -d 3s -q
	run rtla timerlat hist -d 3s -E 10 -b 10 --no-summary
fi
