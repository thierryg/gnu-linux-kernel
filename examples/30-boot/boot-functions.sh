#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# boot-functions.sh - find, in a kernel source tree, the definition of each
# function of the x86-64 boot path, in call order, with file and line, so
# that the path described in the text can be checked against any version.
#
#   sh boot-functions.sh [KSRC]        (default: /opt/linux)
set -eu
src=${1:-/opt/linux}
cd "$src"
# function name and the file where it is defined
while read -r fn file; do
    case $fn in \#*|"") continue ;; esac
    # a C definition starts a line ("type name(" or "name("), an asm one is
    # SYM_*_START*(name), an asm label is "name:"
    line=$(grep -nE "^([a-zA-Z_].*[ *])?$fn\(|SYM_[A-Z_]*START[A-Z_]*\(${fn}[,)]|^${fn}:" \
        "$file" 2>/dev/null | grep -v ';$' | head -n 1 | cut -d: -f1)
    if [ -n "$line" ]; then printf '  %-30s %s:%s\n' "$fn" "$file" "$line"
    else printf '  %-30s %s: NOT FOUND\n' "$fn" "$file"; fi
done <<'LIST'
# legacy entry: real-mode setup, then the decompressor
start_of_setup             arch/x86/boot/header.S
main                       arch/x86/boot/main.c
go_to_protected_mode       arch/x86/boot/pm.c
protected_mode_jump        arch/x86/boot/pmjump.S
startup_32                 arch/x86/boot/compressed/head_64.S
extract_kernel             arch/x86/boot/compressed/misc.c
# UEFI entry: the EFI stub
efi_pe_entry               drivers/firmware/efi/libstub/x86-stub.c
efi_stub_entry             drivers/firmware/efi/libstub/x86-stub.c
exit_boot                  drivers/firmware/efi/libstub/x86-stub.c
# common path
startup_64                 arch/x86/kernel/head_64.S
x86_64_start_kernel        arch/x86/kernel/head64.c
x86_64_start_reservations  arch/x86/kernel/head64.c
start_kernel               init/main.c
setup_arch                 arch/x86/kernel/setup.c
parse_early_param          init/main.c
unknown_bootoption         init/main.c
rest_init                  init/main.c
kernel_init                init/main.c
kernel_init_freeable       init/main.c
do_initcalls               init/main.c
populate_rootfs            init/initramfs.c
prepare_namespace          init/do_mounts.c
run_init_process           init/main.c
LIST
echo
echo "initcall levels (include/linux/init.h):"
grep -nE '^#define (early|pure|core|postcore|arch|subsys|fs|rootfs|device|late)_initcall\(' \
    include/linux/init.h | sed 's/^/  /'
