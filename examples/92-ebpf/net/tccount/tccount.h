/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef TCCOUNT_H
#define TCCOUNT_H
struct pkey { unsigned short eth_proto; unsigned char ip_proto; unsigned char dir; };
struct pval { unsigned long long packets, bytes; };
#endif
