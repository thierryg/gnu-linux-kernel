// SPDX-License-Identifier: GPL-2.0
/*
 * kdt_kv_test.c - KUnit suite for kdt_kv.c: plain cases, a parameterized
 * table, and a resource-managed allocation (kunit_kzalloc is freed by the
 * framework when the test ends, pass or fail).
 */
#include <kunit/test.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include "kdt_kv.h"

struct kv_case {
	const char *in;
	int ret;
	const char *key;
	u32 val;
};

static const struct kv_case kv_cases[] = {
	{ "rate=100",		0,		"rate",		100 },
	{ "mask=0xff",		0,		"mask",		255 },
	{ "mode=0755",		0,		"mode",		493 },
	{ "x_1=4294967295",	0,		"x_1",		U32_MAX },
	{ "big=4294967296",	-ERANGE,	NULL,		0 },
	{ "noequal",		-EINVAL,	NULL,		0 },
	{ "=5",			-EINVAL,	NULL,		0 },
	{ "Rate=1",		-EINVAL,	NULL,		0 },
	{ "rate=abc",		-EINVAL,	NULL,		0 },
	{ "averyveryverylongname=1", -ENAMETOOLONG, NULL,	0 },
};

static void kv_case_desc(const struct kv_case *c, char *desc)
{
	strscpy(desc, c->in, KUNIT_PARAM_DESC_SIZE);
}

KUNIT_ARRAY_PARAM(kv, kv_cases, kv_case_desc);

static void kdt_parse_kv_test(struct kunit *test)
{
	const struct kv_case *c = test->param_value;
	char key[16];
	u32 val = 0;

	KUNIT_ASSERT_EQ(test, kdt_parse_kv(c->in, key, sizeof(key), &val),
			c->ret);
	if (c->ret)
		return;
	KUNIT_EXPECT_STREQ(test, key, c->key);
	KUNIT_EXPECT_EQ(test, val, c->val);
}

static void kdt_csum16_rfc1071_test(struct kunit *test)
{
	/* RFC 1071 section 3 example: sum 0xddf2, checksum ~0xddf2 */
	static const u8 data[] = { 0x00, 0x01, 0xf2, 0x03,
				   0xf4, 0xf5, 0xf6, 0xf7 };

	KUNIT_EXPECT_EQ(test, kdt_csum16(data, sizeof(data)), 0x220d);
}

static void kdt_csum16_verify_test(struct kunit *test)
{
	/* A buffer that carries its own checksum sums to 0xffff -> ~ = 0 */
	u8 *buf = kunit_kzalloc(test, 64, GFP_KERNEL);
	u16 c;
	int i;

	KUNIT_ASSERT_NOT_NULL(test, buf);
	for (i = 0; i < 62; i++)
		buf[i] = i * 37;
	c = kdt_csum16(buf, 62);
	buf[62] = c >> 8;
	buf[63] = c & 0xff;
	KUNIT_EXPECT_EQ(test, kdt_csum16(buf, 64), 0);
	KUNIT_EXPECT_EQ(test, kdt_csum16(buf, 0), 0xffff);
}

static struct kunit_case kdt_kv_test_cases[] = {
	KUNIT_CASE_PARAM(kdt_parse_kv_test, kv_gen_params),
	KUNIT_CASE(kdt_csum16_rfc1071_test),
	KUNIT_CASE(kdt_csum16_verify_test),
	{}
};

static struct kunit_suite kdt_kv_test_suite = {
	.name = "kdt_kv",
	.test_cases = kdt_kv_test_cases,
};

kunit_test_suite(kdt_kv_test_suite);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("KUnit tests for kdt_kv");
