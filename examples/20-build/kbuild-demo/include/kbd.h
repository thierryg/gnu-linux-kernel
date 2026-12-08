/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KBD_H
#define KBD_H

int kbd_add(int a, int b);
int kbd_ns_magic(void);
int kbd_helper_double(int x);
void kbd_stats_init(void);
void kbd_stats_exit(void);

#endif /* KBD_H */
