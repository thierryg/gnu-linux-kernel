################################################################################
# SPDX-License-Identifier: BSD-3-Clause
# kdemo.mk - Buildroot package using the kernel-module infrastructure: built
# after linux, with the same toolchain and configuration, installed into
# target/lib/modules/<kver>/updates. NOT EXECUTED in the lab.
################################################################################
KDEMO_VERSION = 1.0
KDEMO_SITE = $(BR2_EXTERNAL_KDT_PATH)/package/kdemo/src
KDEMO_SITE_METHOD = local
KDEMO_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
