# SPDX-License-Identifier: BSD-3-Clause
# Object only: loaded with iproute2 ("ip link set dev X xdp obj ... sec ...") and bpftool.
CLANG ?= clang
BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_x86 -Wall -Werror \
	-fms-extensions -Wno-microsoft-anon-tag -I../../libbpf/include
all: xdp_actions.bpf.o
%.bpf.o: %.bpf.c ../../libbpf/include/vmlinux.h
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@
clean:
	rm -f *.bpf.o
