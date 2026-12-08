// SPDX-License-Identifier: GPL-2.0
/* style_good.c - the same code after fixing what checkpatch.pl reported. */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/printk.h>

static int counter;

static int print_message(void)
{
	static const char msg[] = "hello world\n";
	const char *cur;

	for (cur = msg; *cur; cur++)
		pr_cont("%c", *cur);
	if (counter)
		counter++;
	return 0;
}

static void __maybe_unused fun(unsigned int a, unsigned int b, unsigned int c)
{
	if (a)
		pr_warn("Warning this is a long printk with 3 parameters a: %u b: %u c: %u\n",
			a, b, c);
	else
		print_message();
}
