#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# resolver.sh - name resolution in user space: NSS order, /etc/hosts,
# resolv.conf, getaddrinfo() from C, the hostname as the kernel keeps it.
set -u
. "$(dirname "$0")/lib.sh"
title "the NSS configuration (glibc reads it, not the kernel)"
run grep -E '^(hosts|networks):' /etc/nsswitch.conf
run grep localhost /etc/hosts
sh_run 'head -2 /etc/resolv.conf; grep -c ^nameserver /etc/resolv.conf'
title "getent walks the same NSS chain as getaddrinfo()"
run getent hosts localhost
run getent ahosts localhost
title "getaddrinfo() from C, and the sockaddr formats"
run sockaddr_info localhost http
title "the hostname is per UTS namespace (kernel.hostname)"
run hostname
run sysctl kernel.hostname kernel.domainname
run unshare --uts sh -c 'hostname superserver; sysctl kernel.hostname; uname -n'
run hostname
