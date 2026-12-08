// SPDX-License-Identifier: BSD-3-Clause
/*
 * kmode.c - user mode (ring 3) meets the hardware protection.
 * Each test runs in a child process and reports the signal it got:
 *   1. read a kernel address (page tables: U/S bit, KPTI)
 *   2. execute a privileged instruction: cli (IOPL), hlt, rdmsr
 *   3. read an I/O port with inb (no ioperm)
 *   4. the same port after ioperm() (root, CAP_SYS_RAWIO): allowed
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/io.h>
#include <sys/wait.h>
#include <unistd.h>

static void handler(int sig, siginfo_t *si, void *ctx)
{
	char msg[160];
	int n;

	(void)ctx;
	n = snprintf(msg, sizeof(msg), "    -> %s, si_code=%d (%s), si_addr=%p\n",
		     sigabbrev_np(sig), si->si_code,
		     si->si_code == SEGV_MAPERR ? "SEGV_MAPERR" :
		     si->si_code == SEGV_ACCERR ? "SEGV_ACCERR" :
		     si->si_code == SI_KERNEL ? "SI_KERNEL: #GP" : "other",
		     si->si_addr);
	if (write(1, msg, n) < 0)
		_exit(2);
	_exit(1);
}

static void run(const char *what, void (*fn)(void))
{
	pid_t pid;

	printf("  %s\n", what);
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		struct sigaction sa;

		memset(&sa, 0, sizeof(sa));
		sa.sa_sigaction = handler;
		sa.sa_flags = SA_SIGINFO;
		sigaction(SIGSEGV, &sa, NULL);
		sigaction(SIGBUS, &sa, NULL);
		fn();
		printf("    -> no fault\n");
		exit(0);
	}
	waitpid(pid, NULL, 0);
}

static void read_kernel(void)
{
	volatile uint64_t *p = (uint64_t *)0xffffffff81000000UL;

	printf("    value %#lx\n", (unsigned long)*p);
}

static void do_cli(void) { __asm__ volatile("cli"); }
static void do_hlt(void) { __asm__ volatile("hlt"); }

static void do_rdmsr(void)
{
	uint32_t lo, hi;

	/* IA32_APIC_BASE: readable only at CPL 0 */
	__asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x1b));
}

static void do_inb(void)
{
	printf("    inb(0x80) = %#x\n", inb(0x80));
}

static void do_ioperm_inb(void)
{
	if (ioperm(0x80, 1, 1)) {
		perror("    ioperm");
		return;
	}
	printf("    after ioperm(0x80): inb(0x80) = %#x\n", inb(0x80));
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	run("load from 0xffffffff81000000 (kernel text area)", read_kernel);
	run("cli  (clear interrupt flag, needs IOPL 3)", do_cli);
	run("hlt  (halt, ring 0 only)", do_hlt);
	run("rdmsr 0x1b (ring 0 only)", do_rdmsr);
	run("inb 0x80 without ioperm", do_inb);
	run("inb 0x80 with ioperm (root)", do_ioperm_inb);
	return 0;
}
