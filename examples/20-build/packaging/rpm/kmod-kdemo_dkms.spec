# SPDX-License-Identifier: BSD-3-Clause
# kmod-kdemo_dkms.spec - a prebuilt "kmod" RPM: the module is compiled at
# package build time against ONE kernel (kver) and the binary .ko is
# shipped. This plain form builds anywhere rpmbuild exists (the lab builds
# it against 7.3.8); see kdemo_dkms-kmodtool.spec for the Fedora/RHEL form.
%global modname kdemo_dkms
%{!?kver: %global kver 7.3.8}
%{!?kdir: %global kdir /lib/modules/%{kver}/build}
# no -debuginfo subpackage: the .ko keeps its symbols (kmodtool handles it)
%global debug_package %{nil}

Name:           kmod-%{modname}
Version:        1.0
Release:        1.k%(echo %{kver} | tr - _)
Summary:        kdemo_dkms kernel module for Linux %{kver}
License:        GPL-2.0-only
Source0:        %{modname}-%{version}.tar.gz
Requires:       kernel-uname-r = %{kver}
Provides:       %{modname}-kmod = %{version}

%description
kdemo_dkms.ko prebuilt for kernel %{kver}.

%prep
%setup -q -n %{modname}-%{version}

%build
make -C %{kdir} M=$PWD modules

%install
install -D -m 0644 %{modname}.ko \
	%{buildroot}/lib/modules/%{kver}/extra/%{modname}/%{modname}.ko

%post
/sbin/depmod -a %{kver} || :

%postun
/sbin/depmod -a %{kver} || :

%files
/lib/modules/%{kver}/extra/%{modname}

%changelog
* Tue Dec 08 2026 Lab User <maintainer@example.invalid> - 1.0-1
- Initial package
