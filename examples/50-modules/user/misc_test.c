// SPDX-License-Identifier: BSD-3-Clause
/*
 * misc_test.c - kselftest-style test (tools/testing/selftests/
 * kselftest_harness.h) run against both twins: /dev/kdt-c-misc and
 * /dev/kdt-rust-misc. Output is KTAP, like every kselftest.
 *
 * Build: gcc -I$KDIR/tools/testing/selftests -I../cmisc misc_test.c
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "kselftest_harness.h"
#include "kdt_misc_ioctl.h"

FIXTURE(misc) {
	int fd;
};

FIXTURE_VARIANT(misc) {
	const char *path;
};

FIXTURE_VARIANT_ADD(misc, c) {
	.path = "/dev/kdt-c-misc",
};

FIXTURE_VARIANT_ADD(misc, rust) {
	.path = "/dev/kdt-rust-misc",
};

FIXTURE_SETUP(misc)
{
	self->fd = open(variant->path, O_RDWR);
	if (self->fd < 0)
		SKIP(return, "%s: %s", variant->path, strerror(errno));
}

FIXTURE_TEARDOWN(misc)
{
	if (self->fd >= 0)
		close(self->fd);
}

TEST_F(misc, hello)
{
	ASSERT_EQ(0, ioctl(self->fd, KDT_MISC_HELLO));
}

TEST_F(misc, value_roundtrip)
{
	__s32 v = -1;

	ASSERT_EQ(0, ioctl(self->fd, KDT_MISC_GET_VALUE, &v));
	EXPECT_EQ(0, v);		/* fresh state per open */
	v = 1234;
	ASSERT_EQ(0, ioctl(self->fd, KDT_MISC_SET_VALUE, &v));
	v = 0;
	ASSERT_EQ(0, ioctl(self->fd, KDT_MISC_GET_VALUE, &v));
	EXPECT_EQ(1234, v);
}

TEST_F(misc, write_then_read)
{
	char buf[64] = { 0 };
	const char msg[] = "same driver, two languages";

	ASSERT_EQ((ssize_t)sizeof(msg), write(self->fd, msg, sizeof(msg)));
	ASSERT_EQ((ssize_t)sizeof(msg), read(self->fd, buf, sizeof(buf)));
	EXPECT_STREQ(msg, buf);
	EXPECT_EQ(0, read(self->fd, buf, sizeof(buf)));	/* EOF */
}

TEST_F(misc, bad_ioctl)
{
	EXPECT_EQ(-1, ioctl(self->fd, _IO('K', 0x7f)));
	EXPECT_EQ(ENOTTY, errno);
}

TEST_F(misc, too_big)
{
	static char big[8192];

	EXPECT_EQ(-1, write(self->fd, big, sizeof(big)));
	EXPECT_EQ(EFBIG, errno);
}

TEST_HARNESS_MAIN
