# SPDX-License-Identifier: BSD-3-Clause
# kdemo-1.0.ebuild - Gentoo ebuild with the linux-mod-r1 eclass. NOT
# EXECUTED in the lab. The module is built by emerge against
# /usr/src/linux; after a kernel upgrade, "emerge @module-rebuild" rebuilds
# every package of the set. linux-mod-r1 signs modules when
# USE=modules-sign (MODULES_SIGN_KEY in make.conf).
EAPI=8

inherit linux-mod-r1

DESCRIPTION="kdemo_dkms kernel module"
HOMEPAGE="https://example.invalid/kdemo"
SRC_URI="https://example.invalid/kdemo_dkms-${PV}.tar.gz"
S="${WORKDIR}/kdemo_dkms-${PV}"

LICENSE="GPL-2"
SLOT="0"
KEYWORDS="~amd64"

CONFIG_CHECK="MODULES"

src_compile() {
	local modlist=( kdemo_dkms=extra )
	linux-mod-r1_src_compile
}
