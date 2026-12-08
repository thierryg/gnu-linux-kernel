/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef TCPBYTES_H
#define TCPBYTES_H
struct tcpstat {
	unsigned long long tx;		/* bytes accepted by tcp_sendmsg() */
	unsigned long long rx;		/* bytes copied to user, tcp_cleanup_rbuf() */
	char comm[16];
};
#endif
