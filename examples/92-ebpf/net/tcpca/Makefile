# SPDX-License-Identifier: BSD-3-Clause
# Object only: registered with "bpftool struct_ops register tcpca.bpf.o".
CLANG ?= clang
BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_x86 -Wall -Werror \
	-fms-extensions -Wno-microsoft-anon-tag -I../../libbpf/include
all: tcpca.bpf.o
%.bpf.o: %.bpf.c ../../libbpf/include/vmlinux.h
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@
clean:
	rm -f *.bpf.o
