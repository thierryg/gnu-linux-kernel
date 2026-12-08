# SPDX-License-Identifier: BSD-3-Clause
# kdemo_1.0.bb - Yocto/OpenEmbedded recipe. "inherit module" (module.bbclass)
# builds against the image's virtual/kernel with the cross toolchain and
# packages the result as kernel-module-kdemo-dkms-<kver>. NOT EXECUTED.
# Add to the image with IMAGE_INSTALL:append = " kernel-module-kdemo-dkms"
# and KERNEL_MODULE_AUTOLOAD += "kdemo_dkms" to load it at boot.
SUMMARY = "kdemo_dkms kernel module"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://kdemo_dkms.c;beginline=1;endline=1;\
md5=50d2ba0afecd20f74c12a4bdbcfcfe61"

inherit module

SRC_URI = "file://Kbuild file://kdemo_dkms.c file://Makefile"
S = "${UNPACKDIR}"

# The Makefile must provide "modules" and "modules_install" targets
# honoring KERNEL_SRC (module.bbclass passes KERNEL_SRC and M=).
RPROVIDES:${PN} += "kernel-module-kdemo-dkms"
