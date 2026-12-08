/* SPDX-License-Identifier: BSD-3-Clause */
/* execsnoop.h - event shared by the BPF program and the loader */
#ifndef EXECSNOOP_H
#define EXECSNOOP_H
#define TASK_COMM_LEN 16
#define FNAME_LEN 128
struct event {
	int pid;
	int ppid;
	unsigned int uid;
	unsigned long long ts_ns;
	char comm[TASK_COMM_LEN];
	char filename[FNAME_LEN];
};
#endif
