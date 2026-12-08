#!/bin/sh
# memleak-bcc.sh - memleak-bpfcc in kernel mode: outstanding kmalloc/
# kmem_cache/page allocations, by stack, from the kmem tracepoints.
# (Part XI covers BCC and eBPF in depth.)
# SPDX-License-Identifier: BSD-3-Clause
set -eu
. "$(dirname "$0")/lib.sh"
load
# BCC compiles its BPF program with clang at start-up: in the VM that
# takes 10-40 s, so keep leaking for a minute
( for i in $(seq 60); do echo leak 20 > $C; sleep 2; done ) &
# -z/-Z filter on the allocated size (bytes_alloc): the 200-byte leak gets
# a 256-byte kmalloc slot, 768 bytes with slub_debug's red zones and
# tracking data. Without a filter the largest outstanding stacks are
# memleak's own (the BPF verifier loading its programs).
echo "\$ memleak-bpfcc -o 1000 -z 200 -Z 1024 --top 2 5 1   # older than 1 s, 200 B-1 KiB"
timeout -s INT 90 memleak-bpfcc -o 1000 -z 200 -Z 1024 --top 2 5 1 2>&1 | grep -vE '^$|WARNING' | head -40 || true
wait
