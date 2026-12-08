# SPDX-License-Identifier: BSD-3-Clause
CFLAGS := -O2 -Wall -Wextra -Werror
all: bench jitdump
jitdump: LDLIBS := -lbpf
clean:
	rm -f bench jitdump
