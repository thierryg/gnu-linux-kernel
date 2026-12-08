# SPDX-License-Identifier: BSD-3-Clause
# Objects only: they are loaded with "bpftool prog load" to show the verifier at work.
# The _bad objects compile fine: clang does not know the verifier's rules.
CLANG ?= clang
BPF_CFLAGS := -g -O2 -target bpf -D__TARGET_ARCH_x86 -Wall -Werror \
	-fms-extensions -Wno-microsoft-anon-tag -I../include
OBJS := $(patsubst %.bpf.c,%.bpf.o,$(wildcard *.bpf.c))
all: $(OBJS)
%.bpf.o: %.bpf.c ../include/vmlinux.h
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@
clean:
	rm -f *.bpf.o
