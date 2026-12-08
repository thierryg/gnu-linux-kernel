#!/bin/sh
# run-all.sh - run every example of examples/ in the lab image (and its VM),
# writing results/<example>.txt and results/versions.txt.
#
#   sh lab/run-all.sh [EXAMPLE...]     default: every examples/*/run.sh
# SPDX-License-Identifier: BSD-3-Clause
set -u
mkdir -p results
{
    echo "lab kernel:   $(make -s -C "$KDIR" kernelversion)"
    echo "gcc:          $(gcc -dumpfullversion)"
    echo "binutils:     $(ld --version | sed -n 1p)"
    echo "rustc:        $(rustc --version)"
    echo "bindgen:      $(bindgen --version)"
    echo "clang:        $(clang --version | sed -n 1p)"
    echo "pahole:       $(pahole --version)"
    echo "qemu:         $(qemu-system-x86_64 --version | sed -n 1p)"
    echo "virtme-ng:    $(vng --version)"
    echo "kmod:         $(kmod --version | sed -n 1p)"
    echo "iproute2:     $(ip -V)"
    echo "nftables:     $(nft --version)"
    echo "bpftool:      $(bpftool version | sed -n 1p)"
    echo "dkms:         $(dkms --version)"
    echo "host CPUs:    $(nproc)"
} > results/versions.txt 2>&1
status=0
if [ $# -eq 0 ]; then
    for d in examples/*/; do d=${d%/}; set -- "$@" "${d#examples/}"; done
fi
for ex in "$@"; do
    [ -f "examples/$ex/run.sh" ] || continue
    echo "== $ex" >&2
    if sh "examples/$ex/run.sh" > "results/$ex.txt" 2>&1; then
        echo "   ok" >&2
    else
        echo "   FAILED (see results/$ex.txt)" >&2
        status=1
    fi
done
exit $status
