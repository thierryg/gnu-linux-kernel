/* SPDX-License-Identifier: GPL-2.0 */
/* kdt_provider.h - API exported by kdt_provider.ko */
#ifndef KDT_PROVIDER_H
#define KDT_PROVIDER_H

void kdt_hello(int number);			/* EXPORT_SYMBOL */
int kdt_add(int a, int b);			/* EXPORT_SYMBOL_GPL */
unsigned int kdt_calls(void);			/* namespace "KDT_DEMO" */

#endif /* KDT_PROVIDER_H */
