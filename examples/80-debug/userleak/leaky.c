// SPDX-License-Identifier: BSD-3-Clause
/* leaky.c - a user program with two leaks and one correct free, to compare
 * valgrind, heaptrack, AddressSanitizer/LeakSanitizer and memleak-bpfcc.
 *   leaky [SECONDS]   with SECONDS > 0 it keeps leaking once per second */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct record { char name[48]; int id; };

__attribute__((noinline)) static struct record *make_record(int id)
{
	struct record *r = malloc(sizeof(*r));

	snprintf(r->name, sizeof(r->name), "record-%d", id);
	r->id = id;
	return r;
}

__attribute__((noinline)) static char *dup_line(const char *s)
{
	return strdup(s);		/* leaked by the caller */
}

int main(int argc, char **argv)
{
	int secs = argc > 1 ? atoi(argv[1]) : 0;

	for (int i = 0; i < 10; i++) {
		struct record *r = make_record(i);

		if (i % 2)
			free(r);	/* half of them are freed */
	}
	dup_line("this line is never freed");
	for (int s = 0; s < secs; s++) {
		make_record(100 + s);
		sleep(1);
	}
	puts("done");
	return 0;
}
