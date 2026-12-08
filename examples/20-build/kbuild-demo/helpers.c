// SPDX-License-Identifier: GPL-2.0
/* helpers.c - compiled with CFLAGS_helpers.o (see Kbuild) */
#include <linux/printk.h>
#include <kbd.h>

int kbd_helper_double(int x)
{
#if KBD_HELPERS_VERBOSE
	pr_debug("kbd_helper_double(%d)\n", x);
#endif
	return 2 * x;
}
