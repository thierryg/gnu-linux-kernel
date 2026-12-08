#!/bin/sh
# bcc.sh - ready-made BCC profiling tools (Debian names: *-bpfcc), each run
# a few seconds against a small workload. Part XI explains how they work.
# BCC compiles each tool's BPF program with clang when it starts, which
# takes 10-40 s in the lab VM: the workloads run in a loop until the tool
# is done, and the timeouts are generous.
# On 7.3, BCC 0.x tools that include <linux/fs.h> fail to compile (a
# static_assert on struct filename that clang evaluates differently):
# profile-bpfcc shows the error, and the bpftrace versions of runqlat,
# biolatency, execsnoop and tcplife (/usr/sbin/*.bt) stand in for the rest.
# SPDX-License-Identifier: BSD-3-Clause
set -eu
cd /tmp
q() { grep -vE '^$|^WARNING|^In file|^\s*\^|warning:|^[0-9]+ warnings? generated|^Possibly lost|^Tracing|^Attaching'; }
# loop CMD in the background until /tmp/bcc.stop exists
bg() { rm -f /tmp/bcc.stop; ( while [ ! -e /tmp/bcc.stop ]; do sh -c "$1" > /dev/null 2>&1; done & ) ; }
stop() { touch /tmp/bcc.stop; sleep 1; }

echo "== profile: on-CPU stack sampling (49 Hz) - fails on 7.3"
bg 'dd if=/dev/urandom of=/dev/null bs=64k count=2000'
echo "\$ profile-bpfcc -K -F 49 -f 3"
timeout -s INT 90 profile-bpfcc -K -F 49 -f 3 2>&1 | grep -E 'error:' | head -2 | cut -c1-160 || true
stop

echo "== offcputime: where tasks block (off-CPU), folded, 3 s"
bg 'sleep 0.05'
echo "\$ offcputime-bpfcc -K -f 3 | grep sleep | sort -k2 -n | tail -3"
timeout -s INT 90 offcputime-bpfcc -K -f 3 2>&1 | q | grep -E 'sleep' | sort -t' ' -k2 -n | tail -3 | cut -c1-220 || true
stop

echo "== funclatency: latency histogram of one kernel function"
bg 'cat /etc/hostname'
echo "\$ funclatency-bpfcc -u -d 3 do_sys_openat2"
timeout -s INT 90 funclatency-bpfcc -u -d 3 do_sys_openat2 2>&1 | q | head -18 || true
stop

echo "== runqlat.bt: run-queue (scheduler) latency, 10 s"
bg 'stress-ng --cpu 4 --timeout 2s'
echo "\$ bpftrace /usr/sbin/runqlat.bt   # Ctrl-C after 10 s"
timeout -s INT 10 bpftrace /usr/sbin/runqlat.bt 2>&1 | q | grep -vE "map element|helper:|delete\(|~~~" | head -14 || true
stop

echo "== biolatency.bt: block I/O latency on null_blk, 5 s"
modprobe null_blk nr_devices=1 > /dev/null 2>&1 || true
bg 'dd if=/dev/nullb0 of=/dev/null bs=4k count=20000 iflag=direct'
echo "\$ bpftrace /usr/sbin/biolatency.bt"
timeout -s INT 5 bpftrace /usr/sbin/biolatency.bt 2>&1 | q | head -12 || true
stop

echo "== execsnoop.bt: new processes, 5 s"
bg 'sleep 1; cat /etc/hostname'
echo "\$ bpftrace /usr/sbin/execsnoop.bt"
timeout -s INT 5 bpftrace /usr/sbin/execsnoop.bt 2>&1 | q | head -5 || true
stop

echo "== tcplife.bt: TCP sessions with duration and bytes (loopback iperf3)"
ip link set lo up
bg 'iperf3 -s -1 & sleep 1; iperf3 -c 127.0.0.1 -t 1; wait'
echo "\$ bpftrace /usr/sbin/tcplife.bt"
timeout -s INT 8 bpftrace /usr/sbin/tcplife.bt 2>&1 | q | head -5 || true
stop
