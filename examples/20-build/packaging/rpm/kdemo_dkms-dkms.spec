# SPDX-License-Identifier: BSD-3-Clause
# kdemo_dkms-dkms.spec - DKMS RPM: ships the sources in /usr/src and lets
# DKMS build the module on the target for each installed kernel (the
# Fedora/RHEL/openSUSE equivalent of the Debian kdemo-dkms package).
%global modname kdemo_dkms

Name:           %{modname}-dkms
Version:        1.0
Release:        1%{?dist}
Summary:        kdemo_dkms kernel module (DKMS sources)
License:        GPL-2.0-only
URL:            https://example.invalid/kdemo
Source0:        %{modname}-%{version}.tar.gz
BuildArch:      noarch
Requires:       dkms
Requires:       kernel-devel

%description
Sources of the kdemo_dkms module, built by DKMS for every installed kernel.

%prep
%setup -q -n %{modname}-%{version}

%build
# Nothing: the module is built on the target by DKMS.

%install
mkdir -p %{buildroot}%{_usrsrc}/%{modname}-%{version}
cp -a dkms.conf Kbuild kdemo_dkms.c %{buildroot}%{_usrsrc}/%{modname}-%{version}/

%post
dkms add -m %{modname} -v %{version} --rpm_safe_upgrade || :
dkms build -m %{modname} -v %{version} || :
dkms install -m %{modname} -v %{version} || :

%preun
dkms remove -m %{modname} -v %{version} --all --rpm_safe_upgrade || :

%files
%{_usrsrc}/%{modname}-%{version}

%changelog
* Tue Dec 08 2026 Lab User <maintainer@example.invalid> - 1.0-1
- Initial package
