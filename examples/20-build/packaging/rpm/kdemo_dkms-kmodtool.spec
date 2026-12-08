# SPDX-License-Identifier: BSD-3-Clause
# kdemo_dkms-kmodtool.spec - RPM Fusion style akmod/kmod spec (kmodtool).
# NOT EXECUTED in the lab: kmodtool and the akmods infrastructure exist
# only on Fedora/RHEL-like systems. Built with
#   rpmbuild -ba kdemo_dkms-kmodtool.spec --define 'kernels 7.3.8-200.fc45.x86_64'
# it produces, per listed kernel, kmod-kdemo_dkms-<kver> (binary .ko);
# built with "--define 'buildforkernels akmod'" it produces
# akmod-kdemo_dkms, which ships the SRPM in /usr/src/akmods/ so that
# akmods rebuilds a kmod RPM on the user's machine for each new kernel.
%if 0%{?fedora}
%global buildforkernels akmod
%global debug_package %{nil}
%endif

%global modname kdemo_dkms

Name:           %{modname}-kmod
Version:        1.0
Release:        1%{?dist}
Summary:        kdemo_dkms kernel module(s)
License:        GPL-2.0-only
Source0:        %{modname}-%{version}.tar.gz

BuildRequires:  kmodtool
%global kdevpkgs buildsys-build-rpmfusion-kerneldevpkgs
%global kflavor %{?buildforkernels:%{buildforkernels}}%{!?buildforkernels:current}
%{!?kernels:BuildRequires: %{kdevpkgs}-%{kflavor}-%{_target_cpu} }

# kmodtool generates the kmod-<name>-<kver> and akmod-<name> sub-packages.
%global kmt_args --target %{_target_cpu} --repo rpmfusion --kmodname %{name}
%global kmt_for %{?buildforkernels:--%{buildforkernels}} \
	%{?kernels:--for-kernels "%{?kernels}"}
%{expand:%(kmodtool %{kmt_args} %{kmt_for} 2>/dev/null) }

%description
The kdemo_dkms module, packaged for akmods/kmod.

%prep
%{?kmodtool_check}
kmodtool %{kmt_args} %{kmt_for} 2>/dev/null
%setup -q -c -T -a 0
for kernel_version in %{?kernel_versions}; do
	cp -a %{modname}-%{version} _kmod_build_${kernel_version%%___*}
done

%build
for kernel_version in %{?kernel_versions}; do
	make -C ${kernel_version##*___} M=${PWD}/_kmod_build_${kernel_version%%___*} modules
done

%install
for kernel_version in %{?kernel_versions}; do
	kv=${kernel_version%%___*}
	install -D -m 0755 _kmod_build_$kv/%{modname}.ko \
		%{buildroot}%{kmodinstdir_prefix}/$kv/%{kmodinstdir_postfix}/%{modname}.ko
done
%{?akmod_install}

%changelog
* Tue Dec 08 2026 Lab User <maintainer@example.invalid> - 1.0-1
- Initial package
