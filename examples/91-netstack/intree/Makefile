# SPDX-License-Identifier: GPL-2.0
# Rebuild, as out-of-tree modules, in-tree modules that the lab kernel does not
# enable (CONFIG_NETFILTER_NETLINK_QUEUE, CONFIG_NFT_QUEUE, CONFIG_NF_LOG_SYSLOG,
# CONFIG_NETFILTER_NETLINK_HOOK,
# CONFIG_INET_DIAG, CONFIG_UNIX_DIAG). run.sh copies the sources from $(KDIR).
obj-m += nfnetlink_queue.o nft_queue.o nf_log_syslog.o nfnetlink_hook.o
obj-m += inet_diag.o tcp_diag.o udp_diag.o unix_diag.o
unix_diag-y := diag.o
CFLAGS_diag.o += -I$(KDIR)/net/unix

KDIR ?= /opt/linux

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules
