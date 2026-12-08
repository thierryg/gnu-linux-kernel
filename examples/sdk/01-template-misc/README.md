<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 01-template-misc: misc character device template

`/dev/sdkmisc`: a byte FIFO with blocking and non-blocking `read()`/`write()`, `poll()`,
`ioctl()` with a 32/64-bit clean UAPI header (`sdkmisc.h`), a sysfs attribute and a
module parameter. `user/sdkmisc_test.c` checks every path (EAGAIN, ENOTTY, partial write,
reader woken by a writer).

Use it whenever a driver needs one device node and no class of its own: replace the FIFO
by the hardware, keep the locking pattern (mutex around the state, never held while
sleeping on a wait queue), register the misc device last and deregister it first. Allocate
an ioctl magic number in `Documentation/userspace-api/ioctl/ioctl-number.rst` before
upstreaming, and move the header to `include/uapi/linux/`.
