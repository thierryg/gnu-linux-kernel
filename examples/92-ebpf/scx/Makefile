# SPDX-License-Identifier: BSD-3-Clause
# scx_mini: sched_ext scheduler built against the kernel tree's sched_ext headers
# (tools/sched_ext/include) and the distribution's libbpf.
KSRC    ?= /opt/linux
SCXINC  := $(KSRC)/tools/sched_ext/include
CLANG   ?= clang
BPFTOOL ?= bpftool
BPF_CFLAGS := -g -O2 -mcpu=v3 -target bpf -D__TARGET_ARCH_x86 -Wall -Werror \
	-Wno-compare-distinct-pointer-types -fms-extensions -Wno-microsoft-anon-tag \
	-I../libbpf/include -I$(SCXINC) -I$(SCXINC)/bpf-compat
CFLAGS  := -O2 -g -Wall -Werror -I$(SCXINC) -I.

all: scx_mini

../libbpf/include/vmlinux.h:
	$(MAKE) -C ../libbpf/execsnoop ../include/vmlinux.h

scx_mini.bpf.o: scx_mini.bpf.c ../libbpf/include/vmlinux.h
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

scx_mini.skel.h: scx_mini.bpf.o
	$(BPFTOOL) gen skeleton $< name scx_mini > $@

scx_mini: scx_mini.c scx_mini.skel.h
	$(CC) $(CFLAGS) -o $@ $< -lbpf -lelf -lz

clean:
	rm -f scx_mini *.o *.skel.h
