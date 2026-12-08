#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# boot-tiny.sh OUTDIR INIT - pack INIT and a static busybox into an initramfs
# with the kernel's own usr/gen_init_cpio, then boot OUTDIR's bzImage under
# QEMU/KVM (no virtme-ng: the tiny kernel has no virtio, 9p or modules).
set -eu
o=$1 init=$2
w=$(mktemp -d)
cat > "$w/list" <<EOT
dir /bin 755 0 0
dir /proc 755 0 0
dir /dev 755 0 0
nod /dev/console 600 0 0 c 5 1
file /bin/busybox /usr/bin/busybox 755 0 0
file /init $init 755 0 0
EOT
echo "$ usr/gen_init_cpio list | gzip -9 > initramfs.cpio.gz"
"$o/usr/gen_init_cpio" "$w/list" | gzip -9 > "$w/initramfs.cpio.gz"
ls -l "$w/initramfs.cpio.gz" | awk '{print $5, "initramfs.cpio.gz"}'
kvm=""; [ -w /dev/kvm ] && kvm="-enable-kvm"
echo "$ qemu-system-x86_64 $kvm -m 128M -nographic -no-reboot -kernel bzImage \
-initrd initramfs.cpio.gz -append 'console=ttyS0 panic=-1'"
# shellcheck disable=SC2086
timeout 120 qemu-system-x86_64 $kvm -m 128M -nographic -no-reboot \
	-kernel "$o/arch/x86/boot/bzImage" -initrd "$w/initramfs.cpio.gz" \
	-append "console=ttyS0 panic=-1" < /dev/null 2>&1 | tr -d '\r' |
	sed 's/\x1b\[[0-9;?]*[a-zA-Z]//g; s/^.*Booting from ROM[^L]*//' |
	grep -v -E '^[[:space:]]*$' > "$w/log" || true
keep='Linux version|Command line|Memory:|kdemo|Run /init|^--- init|bonjour'
keep="$keep|built-in|CONFIG_KDEMO|^Linux|reboot:"
grep -E "$keep" "$w/log"
echo "($(wc -l < "$w/log") console lines in total)"
rm -rf "$w"
