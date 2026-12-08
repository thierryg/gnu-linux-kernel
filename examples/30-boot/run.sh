#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# run.sh - Part III examples: booting Linux.
# Run in the lab container from the repository root:
#   tar c lab examples/30-boot | docker run --rm -i --device /dev/kvm \
#     -e VM_CPUS=2 -e VM_MEM=1G lab/kernel:7.3 sh -c 'tar x && sh examples/30-boot/run.sh'
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
KDIR=${KDIR:-/opt/linux}
export KDIR
bz=$KDIR/arch/x86/boot/bzImage
w=/tmp/30-boot
rm -rf "$w"; mkdir -p "$w"
say() { printf '$ %s\n' "$*"; }
run() { say "$*"; "$@"; }
section() { printf '\n======== %s ========\n' "$*"; }
cd "$here"

# sections added last (III.5, III.7): "sh run.sh extra" runs only these
extra_sections() {
    section "III.5 the boot path in the 7.3.8 sources"
    run sh "$here/boot-functions.sh" "$KDIR"
    section "III.7 PID 1 (lab VM)"
    say vng --run "$KDIR" --exec "sh examples/30-boot/pid1-info.sh"
    (cd "$top"
     kvm="--disable-kvm"; [ -w /dev/kvm ] && kvm=""
     # shellcheck disable=SC2086
     vng --run "$KDIR" $kvm --cpus "${VM_CPUS:-2}" --memory "${VM_MEM:-1G}" \
         --rwdir /work --user root --exec "sh $here/pid1-info.sh")
}
if [ "${1:-}" = extra ]; then
    extra_sections
    exit 0
fi

section "III.2 the bzImage: setup header and EFI stub"
run file "$bz"
run python3 -I bzimage-header.py "$bz"
say "grep -E '^CONFIG_(EFI|EFI_STUB|EFI_MIXED|KERNEL_GZIP|RANDOMIZE_BASE|RELOCATABLE|CMDLINE_BOOL)=' .config"
grep -E '^CONFIG_(EFI|EFI_STUB|EFI_MIXED|KERNEL_GZIP|RANDOMIZE_BASE|RELOCATABLE|CMDLINE_BOOL)=' "$KDIR/.config"

section "III.3 Secure Boot: signing the EFI-stub kernel"
run sh sbsign-demo.sh "$w/sb" "$bz"

section "III.6 building the initramfs"
run sh mkinitramfs.sh "$w"
say "cpio -t < early.cpio   # the first, uncompressed archive (gen_init_cpio)"
cpio -t --quiet < "$w/early.cpio"
say "zcat main.cpio.gz | cpio -t | head"
zcat "$w/main.cpio.gz" | cpio -t --quiet | head -n 12
say "od -A d -c -N 6 main.cpio.gz | head -1; od -c -N 6 early.cpio   # magics"
od -A d -t x1 -N 4 "$w/main.cpio.gz" | head -n 1
od -A d -c -N 6 "$w/early.cpio" | head -n 1

section "III.5/III.7 booting it with QEMU (-kernel/-initrd/-append)"
cmdline="console=ttyS0 quiet panic=-1 initcall_debug log_buf_len=4M printk.time=1 \
bootparm.level=7 FOO=bar single -- arg1 arg2"
say qemu-system-x86_64 -enable-kvm -cpu host -m 512M -smp 2 -kernel bzImage \
    -initrd initramfs.img -append "\"$cmdline\"" -nographic -no-reboot
s=$(date +%s)
sh qemu-boot.sh "$bz" "$w/initramfs.img" "$cmdline" "$w/boot1.log"
echo "(wall clock: $(( $(date +%s) - s )) s from qemu start to power-off)"
say "console output, without the dmesg dump:"
sed '/=== DMESG BEGIN/,/=== DMESG END/d' "$w/boot1.log"
sed -n '/=== DMESG BEGIN/,/=== DMESG END/p' "$w/boot1.log" | sed '1d;$d' > "$w/dmesg1.txt"
echo "(kernel log: $(wc -l < "$w/dmesg1.txt") lines)"
say "grep -iE 'command line|Run /init|Freeing|initramfs|Write protect' dmesg"
grep -iE 'command line|Run /init|Freeing|initramfs|Write protect' "$w/dmesg1.txt" || echo "(no match)"

section "III.8 boot time: phases and initcalls"
run sh boot-phases.sh "$w/dmesg1.txt"
run sh initcall-top.sh "$w/dmesg1.txt" 10

section "III.7 rdinit= pointing to a missing program"
cmdline="console=ttyS0 panic=-1 rdinit=/sbin/missing"
say qemu-system-x86_64 ... -append "\"$cmdline\""
sh qemu-boot.sh "$bz" "$w/initramfs.img" "$cmdline" "$w/boot2.log"
grep -E 'Kernel command line|rdinit|/dev/root|VFS|root=|Kernel panic|prepare_namespace|kernel_init|Rebooting' \
    "$w/boot2.log" || echo "(no match)"

section "III.6 bootconfig (tools/bootconfig)"
run make -s -C "$KDIR/tools/bootconfig"
bc=$KDIR/tools/bootconfig/bootconfig
cp "$w/initramfs.img" "$w/initramfs-bc.img"
say bootconfig -a bootconfig/demo.bconf initramfs-bc.img
"$bc" -a bootconfig/demo.bconf "$w/initramfs-bc.img"
say bootconfig -l initramfs-bc.img
"$bc" -l "$w/initramfs-bc.img"
say bootconfig initramfs-bc.img
"$bc" "$w/initramfs-bc.img"
say "tail -c 32 initramfs-bc.img | od -A d -c   # size, checksum, #BOOTCONFIG magic"
tail -c 32 "$w/initramfs-bc.img" | od -A d -c
cmdline="console=ttyS0 loglevel=5 panic=-1 bootconfig INITMODE=short"
say qemu-system-x86_64 ... -initrd initramfs-bc.img -append "\"$cmdline\""
sh qemu-boot.sh "$bz" "$w/initramfs-bc.img" "$cmdline" "$w/boot3.log"
grep -iE "bootconfig|=== /init|/proc/cmdline" "$w/boot3.log" || true
say "grep BOOT_CONFIG $KDIR/.config"
grep -E 'BOOT_CONFIG' "$KDIR/.config" || true

section "III.4 kernel command line and module parameters (lab VM)"
run make -s -C bootparm KDIR="$KDIR"
run modinfo -p bootparm/bootparm.ko
vmline="bootparm.level=7 bootparm.ports=10,20,30 dummy.numdummies=3 bogus FOO=bar"
say vng --run "$KDIR" --append "\"$vmline\"" --exec "sh examples/30-boot/vm-params.sh"
cd "$top"
kvm="--disable-kvm"; [ -w /dev/kvm ] && kvm=""
# shellcheck disable=SC2086
vng --run "$KDIR" $kvm --cpus "${VM_CPUS:-2}" --memory "${VM_MEM:-1G}" --rwdir /work \
    --user root --append "$vmline" --exec "sh $here/vm-params.sh"
cd "$here"

section "III.9 U-Boot images: legacy uImage and FIT"
run make -s -C "$KDIR" scripts_dtc CHECK_DTBS=y
run sh fit-demo.sh "$w/fit" "$bz" "$w/initramfs.img"
say "dumpimage -l signed.itb | grep -E 'Sign algo|Hash algo'   # what U-Boot will check"
dumpimage -l "$w/fit/signed.itb" | grep -E 'Sign algo|Hash algo'

make -s -C bootparm KDIR="$KDIR" clean

extra_sections
