#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kconfig-demo.sh SRCTREE OUTDIR FRAGDIR - configuration targets and tools:
# tinyconfig, merge_config.sh with fragments, scripts/config, olddefconfig,
# listnewconfig/helpnewconfig, a "select" that breaks a dependency,
# savedefconfig and diffconfig. Everything is done out of tree (O=).
set -eu
src=$1 o=$2 frag=$3
here=$(cd "$(dirname "$0")" && pwd)
cd "$src"
run() { echo "$ $*"; "$@"; }
cfg() { grep -E "^(# )?CONFIG_($1)[= ]" "$2" || true; }

# 1. tinyconfig = allnoconfig + kernel/configs/tiny.config (+ arch tiny.config)
run make -s O="$o/tiny32" tinyconfig
echo "$ grep -E 'CONFIG_(64BIT|X86_32|KERNEL_XZ|PRINTK)[= ]' $o/tiny32/.config"
cfg '64BIT|X86_32|KERNEL_XZ|PRINTK' "$o/tiny32/.config"
echo "$ grep -c '=y' .config"; grep -c '=y' "$o/tiny32/.config"

# 2. tinyconfig + two fragments. merge_config.sh -m only merges the files
#    (later files win); olddefconfig then resolves dependencies, and some
#    requested values may not survive: check-fragment.sh lists them.
#    (Without -m, merge_config.sh runs "make alldefconfig" itself and also
#    compares every line of the base .config: very noisy when the base is a
#    full 32-bit tinyconfig and the fragment switches to 64BIT.)
run make -s O="$o/tiny64" tinyconfig
echo "$ scripts/kconfig/merge_config.sh -m -O $o/tiny64 $o/tiny64/.config \
tiny64.config kdemo.config"
scripts/kconfig/merge_config.sh -m -O "$o/tiny64" "$o/tiny64/.config" \
	"$frag/tiny64.config" "$frag/kdemo.config" 2>&1 |
	grep -E '^Value of|^Previous|^New|written' | head -n 6
echo "..."
run make -s O="$o/tiny64" olddefconfig
echo "$ check-fragment.sh .config tiny64.config kdemo.config"
sh "$here/check-fragment.sh" "$o/tiny64/.config" \
	"$frag/tiny64.config" "$frag/kdemo.config"
echo "$ grep -E 'CONFIG_(KDEMO.*|CRC32|64BIT|KERNEL_ZSTD)[= ]' $o/tiny64/.config"
cfg 'KDEMO.*|CRC32|64BIT|KERNEL_ZSTD' "$o/tiny64/.config"

# 3. scripts/config edits .config without dependency checking...
cp "$o/tiny64/.config" "$o/edit.config"
echo "$ scripts/config --file edit.config -d KDEMO_STATS -e KDEMO_LANG_EN -d \
KDEMO_LANG_FR --set-val KDEMO_REPEAT 9"
scripts/config --file "$o/edit.config" -d KDEMO_STATS -e KDEMO_LANG_EN \
	-d KDEMO_LANG_FR --set-val KDEMO_REPEAT 9
echo "$ scripts/config --file edit.config --state KDEMO_REPEAT --state KDEMO_STATS"
scripts/config --file "$o/edit.config" --state KDEMO_REPEAT --state KDEMO_STATS
# ... olddefconfig then validates it (KDEMO_REPEAT=9 is outside "range 1 5")
echo "$ make O=... KCONFIG_CONFIG=edit.config olddefconfig"
make -s O="$o/tiny64" KCONFIG_CONFIG="$o/edit.config" olddefconfig
cfg 'KDEMO_(STATS|LANG_EN|LANG_FR|REPEAT)' "$o/edit.config"

# 4. listnewconfig / helpnewconfig on a .config that predates kdemo
grep -v 'KDEMO' "$o/tiny64/.config" > "$o/old.config"
echo "$ make O=... KCONFIG_CONFIG=old.config listnewconfig"
make -s O="$o/tiny64" KCONFIG_CONFIG="$o/old.config" listnewconfig
echo "$ make O=... KCONFIG_CONFIG=old.config helpnewconfig | head -n 12"
make -s O="$o/tiny64" KCONFIG_CONFIG="$o/old.config" helpnewconfig | head -n 12

# 5. select ignores the dependencies of the selected symbol
cp "$o/tiny64/.config" "$o/abuse.config"
scripts/config --file "$o/abuse.config" -e KDEMO_SELECT_ABUSE
echo "$ scripts/config -e KDEMO_SELECT_ABUSE && make olddefconfig"
make -s O="$o/tiny64" KCONFIG_CONFIG="$o/abuse.config" olddefconfig 2>&1
cfg 'NET|NET_SCHED' "$o/abuse.config"

# 6. savedefconfig: the minimal file that regenerates the same .config
run make -s O="$o/tiny64" savedefconfig
echo "$ wc -l .config defconfig"
(cd "$o/tiny64" && wc -l .config defconfig)
echo "$ grep -E 'KDEMO|SERIAL|64BIT' defconfig"
grep -E 'KDEMO|SERIAL|64BIT' "$o/tiny64/defconfig"
echo "$ scripts/diffconfig tiny32/.config tiny64/.config | head -n 20"
scripts/diffconfig "$o/tiny32/.config" "$o/tiny64/.config" > "$o/diffconfig.txt"
head -n 20 "$o/diffconfig.txt"
echo "$ scripts/diffconfig tiny32/.config tiny64/.config | wc -l"
wc -l < "$o/diffconfig.txt"
echo "$ grep -E '^[+-]?(64BIT|KDEMO|PRINTK|KERNEL_) ' diffconfig.txt   (+ added, - \
removed, a -> b changed)"
grep -E '^[+-]?(64BIT|KDEMO|PRINTK|KERNEL_)' "$o/diffconfig.txt" | head -n 12

# 7. A configuration topic target applied on top of tinyconfig
echo "$ make O=kvm tinyconfig kvm_guest.config && grep -c '=y' kvm/.config"
make -s O="$o/kvm" tinyconfig kvm_guest.config >/dev/null 2>&1
grep -c '=y' "$o/kvm/.config"

# 8. How big is the configuration space?
echo "$ grep -rhE '^[[:space:]]*(menu)?config ' --include='Kconfig*' . | wc -l"
grep -rhE '^[[:space:]]*(menu)?config ' --include='Kconfig*' . | wc -l
echo "$ make O=x86def defconfig && wc -l x86def/.config; grep -c '=m\$' x86def/.config"
make -s O="$o/x86def" defconfig
wc -l < "$o/x86def/.config"; grep -c '=m$' "$o/x86def/.config"
