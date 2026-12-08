#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part XI (eBPF and bpftrace): build everything in the container, then run
# the examples in the lab VM (one boot per chapter group).
#   cd R && tar c lab examples/92-ebpf | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 \
#     sh -c 'tar x && sh examples/92-ebpf/run.sh' > results/92-ebpf.txt 2>&1
set -eu
R=$(cd "$(dirname "$0")/../.." && pwd)
E=/work/examples/92-ebpf
if [ "$R/examples/92-ebpf" != $E ]; then	# the image's workdir is /work
	mkdir -p /work/examples
	rm -rf $E && cp -r "$R/examples/92-ebpf" $E
fi
. $E/scripts/lib.sh
cd $E

sec "toolchain (container)"
x "make -s -C /opt/linux kernelversion"
x "clang --version | head -1"
x "bpftool version"
x "bpftrace --version"
x "dpkg -s libbpf-dev | grep Version"
x "pahole --version"

sec "build: libbpf CO-RE tools, network programs, sched_ext scheduler"
x "make -C libbpf/hello ../include/vmlinux.h"
x "wc -l libbpf/include/vmlinux.h; grep -c '^struct .* {' libbpf/include/vmlinux.h"
for d in libbpf/hello libbpf/execsnoop libbpf/vfslat libbpf/tcpbytes libbpf/ufunc \
	 libbpf/itertask libbpf/lsmdeny libbpf/cgdev libbpf/verifier net/xdpfw net/xdpact \
	 net/tccount net/cgskb net/sockfilter net/sockmap net/tcpca scx user; do
	echo "\$ make -C $d"
	make -C $d 2>&1 | grep -E 'warning|error|clang|bpftool|^cc' | sed 's|-I[^ ]*||g; s|  *| |g'
done
x "ls -l libbpf/execsnoop/execsnoop.bpf.o libbpf/execsnoop/execsnoop.skel.h libbpf/execsnoop/execsnoop"
echo "\$ make -C /opt/linux/tools/sched_ext O=/tmp/scxbuild scx_simple   (upstream example)"
mkdir -p /tmp/scxbuild
make -s -j"$(nproc)" -C /opt/linux/tools/sched_ext O=/tmp/scxbuild scx_simple >/tmp/scx.log 2>&1 \
	&& echo "built /tmp/scxbuild/build/bin/scx_simple" || tail -5 /tmp/scx.log

sec "XI.2 inspecting objects without a kernel (container)"
x "llvm-objdump -h libbpf/verifier/null_good.bpf.o | grep -vE '^$'"
x "llvm-objdump -d --no-show-raw-insn libbpf/verifier/null_good.bpf.o"
x "llvm-objdump -d -S --no-show-raw-insn libbpf/hello/hello.bpf.o | head -40"
x "bpftool btf dump file libbpf/verifier/null_good.bpf.o"
x "grep -nE 'struct (hello_bpf|bpf_object_skeleton)|static inline .*hello_bpf__(open|load|attach|destroy)|__elf_bytes|maps;|progs;|links;|struct hello_bpf__(bss|rodata)' libbpf/hello/hello.skel.h | head -20"
x "llvm-readelf -r libbpf/execsnoop/execsnoop.bpf.o | head -12"
x "bpftool gen min_core_btf /opt/linux/vmlinux /tmp/min.btf libbpf/execsnoop/execsnoop.bpf.o && ls -l /opt/linux/vmlinux /tmp/min.btf | awk '{print \$5, \$9}' && bpftool btf dump file /tmp/min.btf | grep -E \"STRUCT|FUNC_PROTO\" | head -8"

cd "$R"
for s in ${ONLY:-tools bpftrace libbpf net scx perf bcc}; do
	echo
	echo "######## VM: inner-$s.sh ########"
	VM_CPUS=${VM_CPUS:-2} VM_MEM=${VM_MEM:-1G} lab/vm.sh sh $E/inner-$s.sh || echo "[inner-$s.sh exit $?]"
done
