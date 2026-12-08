# SPDX-License-Identifier: BSD-3-Clause
# common.mk - shared rules for the libbpf CO-RE tools of Part XI.
# A tool's Makefile sets APP (and optionally BPF, EXTRA_LDLIBS) and includes this file:
#   APP := execsnoop
#   include ../common.mk
# Pipeline:  vmlinux BTF --bpftool btf dump--> vmlinux.h
#   APP.bpf.c --clang -target bpf--> APP.bpf.o --bpftool gen skeleton--> APP.skel.h
#            APP.c + APP.skel.h --cc--> APP (linked with libbpf)
CLANG   ?= clang
BPFTOOL ?= bpftool
CC      ?= cc
# BTF source: the lab kernel's vmlinux. Do NOT use /sys/kernel/btf/vmlinux in the
# container: that is the *host* kernel, not 7.3.8.
VMLINUX ?= /opt/linux/vmlinux
ARCH    := $(shell uname -m | sed -e 's/x86_64/x86/' -e 's/aarch64/arm64/')
COMMON  := $(dir $(lastword $(MAKEFILE_LIST)))
BPF     ?= $(APP)
# -fms-extensions: since 6.19 the kernel is built with -fms-extensions and its BTF
# contains anonymous embedded structs ("struct renamedata;" inside a struct), which
# vmlinux.h reproduces; without the flag clang rejects vmlinux.h.
BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_$(ARCH) -Wall -Werror \
	-fms-extensions -Wno-microsoft-anon-tag -I$(COMMON)include
CFLAGS  ?= -O2 -g -Wall -Wextra -Werror
LDLIBS  := -lbpf -lelf -lz $(EXTRA_LDLIBS)

all: $(APP)

$(COMMON)include/vmlinux.h:
	@mkdir -p $(COMMON)include
	$(BPFTOOL) btf dump file $(VMLINUX) format c > $@

%.bpf.o: %.bpf.c $(COMMON)include/vmlinux.h $(filter-out %.skel.h,$(wildcard *.h))
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

%.skel.h: %.bpf.o
	$(BPFTOOL) gen skeleton $< > $@

$(APP): $(APP).c $(addsuffix .skel.h,$(BPF))
	$(CC) $(CFLAGS) -I$(COMMON)include -o $@ $< $(LDLIBS)

clean:
	rm -f $(APP) *.bpf.o *.skel.h

.PHONY: all clean
.SECONDARY:
