// SPDX-License-Identifier: GPL-2.0
/* style_bad.c - the slide examples, as checkpatch.pl sees them. Never built. */
#include <linux/kernel.h>
#include <linux/module.h>

int ThisVariableIsATemporaryCounter = 0;

int fonction(void)
{
    char msg[] = "hello world\n";
    char *end = msg + sizeof(msg);
    char *cur;
    for (cur = msg; cur != end; ++cur)
    {
        printk("%c", *cur);
    }
    if (ThisVariableIsATemporaryCounter) ThisVariableIsATemporaryCounter++; return 0;
}

void fun(int a, int b, int c)
{
	if (a)
		printk(KERN_WARNING "Warning this is a long printk with "
				    "3 parameters a: %u b: %u c: %u \n", a, b, c);
	else
		fonction();
}
