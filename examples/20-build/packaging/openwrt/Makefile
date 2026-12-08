# SPDX-License-Identifier: BSD-3-Clause
# OpenWrt package Makefile (package/kernel/kdemo/Makefile): KernelPackage
# builds kmod-kdemo-dkms as an .ipk/.apk tied to the exact kernel of the
# firmware; AUTOLOAD writes /etc/modules.d/50-kdemo_dkms. NOT EXECUTED.
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=kdemo_dkms
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define KernelPackage/kdemo-dkms
  SUBMENU:=Other modules
  TITLE:=kdemo_dkms example module
  FILES:=$(PKG_BUILD_DIR)/kdemo_dkms.ko
  AUTOLOAD:=$(call AutoLoad,50,kdemo_dkms)
endef

define Build/Compile
	$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" modules
endef

$(eval $(call KernelPackage,kdemo-dkms))
