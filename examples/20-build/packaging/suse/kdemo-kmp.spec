# SPDX-License-Identifier: BSD-3-Clause
# kdemo-kmp.spec - SUSE Kernel Module Package (KMP). NOT EXECUTED in the
# lab. %suse_kernel_module_package generates one kdemo-kmp-<flavor>
# sub-package per kernel flavor (default, rt, ...); modules go to
# /lib/modules/<kver>-<flavor>/updates/ and weak-modules2 adds symlinks for
# later kernels of the same kABI, so a kernel update does not need a rebuild.
Name:           kdemo
Version:        1.0
Release:        0
Summary:        kdemo_dkms kernel module
License:        GPL-2.0-only
Source0:        kdemo_dkms-%{version}.tar.gz
BuildRequires:  %kernel_module_package_buildreqs

%suse_kernel_module_package

%description
The kdemo_dkms module as a SUSE KMP.

%prep
%setup -q -n kdemo_dkms-%{version}
set -- *
mkdir source
mv "$@" source/
mkdir obj

%build
for flavor in %flavors_to_build; do
	rm -rf obj/$flavor
	cp -r source obj/$flavor
	make -C %{kernel_source $flavor} modules M=$PWD/obj/$flavor
done

%install
export INSTALL_MOD_PATH=$RPM_BUILD_ROOT
export INSTALL_MOD_DIR=updates
for flavor in %flavors_to_build; do
	make -C %{kernel_source $flavor} modules_install M=$PWD/obj/$flavor
done

%changelog
