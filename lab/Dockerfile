# Lab image for "The GNU/Linux Kernel: Drivers and Network Stack".
#
# Debian 13 (trixie) with everything needed to build a kernel and its modules
# (GCC 14, Rust, bindgen, pahole), to run it under QEMU/KVM (virtme-ng boots the
# kernel with the container's own file system as its root, read-only), and the
# user-space tools the document uses: iproute2, nftables, ethtool, bpftool,
# clang/libbpf for eBPF, perf-like tracing through ftrace, gdb, dkms.
#
# The kernel itself (KERNEL_VERSION, latest stable when the lab was written) is
# downloaded, verified against kernel.org's sha256sums, configured from
# x86_64 defconfig + lab/kernel.fragment, and built in /opt/linux, which is
# also the KDIR used to build the out-of-tree modules of examples/.
FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        gcc g++ make bc bison flex libelf-dev libdw-dev libssl-dev libncurses-dev dwarves cpio kmod \
        xz-utils zstd lz4 rsync git curl ca-certificates gnupg file patch quilt \
        rustc rust-src rustfmt bindgen libclang-dev clang lld llvm \
        libbpf-dev bpftool linux-libc-dev \
        qemu-system-x86 qemu-utils busybox-static udev \
        iproute2 iputils-ping nftables iptables ethtool tcpdump socat netcat-openbsd \
        procps psmisc pciutils usbutils strace gdb trace-cmd \
        python3 python3-venv python3-pip shellcheck dkms sparse \
    && rm -rf /var/lib/apt/lists/*

RUN python3 -m venv /opt/venv && /opt/venv/bin/pip install --no-cache-dir virtme-ng
ENV PATH=/opt/venv/bin:$PATH

ARG KERNEL_VERSION=7.3.8
ENV KERNEL_VERSION=$KERNEL_VERSION KDIR=/opt/linux
RUN set -e; major=${KERNEL_VERSION%%.*}; cd /opt; \
    curl -fsSLO https://cdn.kernel.org/pub/linux/kernel/v$major.x/linux-$KERNEL_VERSION.tar.xz; \
    curl -fsSL https://cdn.kernel.org/pub/linux/kernel/v$major.x/sha256sums.asc \
      | grep " linux-$KERNEL_VERSION.tar.xz\$" | sha256sum -c -; \
    tar xf linux-$KERNEL_VERSION.tar.xz; rm linux-$KERNEL_VERSION.tar.xz; \
    mv linux-$KERNEL_VERSION linux

COPY kernel.fragment /opt/kernel.fragment
# virtme-ng writes its own .config (defconfig + what it needs to boot); the guest
# options of kernel/configs/kvm_guest.config and the lab fragment are merged on top.
# lab/config-check.sh lists every fragment option that did not survive olddefconfig.
COPY config-check.sh /opt/config-check.sh
RUN set -e; cd /opt/linux; vng --kconfig >/dev/null; \
    ./scripts/kconfig/merge_config.sh -m .config kernel/configs/kvm_guest.config \
        /opt/kernel.fragment >/dev/null; \
    make -s olddefconfig; sh /opt/config-check.sh /opt/kernel.fragment .config; \
    make -s -j"$(nproc)" bzImage modules >/tmp/build.log 2>&1 || { tail -40 /tmp/build.log; exit 1; }; \
    make -s modules_install INSTALL_MOD_STRIP=1 >/dev/null; \
    make -s headers_install INSTALL_HDR_PATH=/opt/linux-headers >/dev/null

# A second build of the same sources, in /opt/linux-kasan, with KASAN (the
# Kernel Address Sanitizer): with GCC, Rust support excludes KASAN, so the main
# kernel has Rust and this one has KASAN. Boot it with KDIR=/opt/linux-kasan lab/vm.sh.
RUN set -e; cp -a /opt/linux /opt/linux-kasan; cd /opt/linux-kasan; \
    cp .config /tmp/config; make -s mrproper; cp /tmp/config .config; \
    ./scripts/config -d RUST -e KASAN -e KASAN_GENERIC -e KASAN_INLINE \
        --set-str LOCALVERSION -kasan; \
    make -s olddefconfig; \
    make -s -j"$(nproc)" bzImage modules >/tmp/build.log 2>&1 || { tail -40 /tmp/build.log; exit 1; }; \
    make -s modules_install INSTALL_MOD_STRIP=1 >/dev/null
WORKDIR /work

# Tools used by the examples that do not affect the kernel build (kept in a last
# layer so that adding one does not rebuild the kernel).
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        bpftrace linux-perf iperf3 kexec-tools u-boot-tools sbsigntool rt-tests stress-ng \
        gpiod i2c-tools hdparm fdisk e2fsprogs \
        systemtap systemtap-runtime bpfcc-tools python3-bpfcc valgrind heaptrack \
        sysstat numactl rtla \
    && rm -rf /var/lib/apt/lists/*
# User-space network programming in five languages (Part X): C/C++ (liburing,
# standalone Asio), Go, Rust (cargo), Python 3 (scapy, pyroute2)
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        golang-go cargo liburing-dev libasio-dev libmnl-dev libnl-3-dev libnl-route-3-dev \
        python3-scapy python3-pyroute2 \
        rpm debhelper dh-dkms fakeroot \
        wireguard-tools conntrack radvd libnetfilter-queue-dev can-utils mtd-utils \
        alsa-utils v4l-utils evtest libusb-1.0-0-dev libdrm-tests \
    && rm -rf /var/lib/apt/lists/*
# drgn (live kernel introspection in Python) and damo (DAMON user-space tool)
RUN /opt/venv/bin/pip install --no-cache-dir drgn damo

# SystemTap 5.6 from source (Part VIII.11). Debian 13's systemtap 5.1 predates
# kernel 7.x and its kernel modules no longer build; it stays in /usr/bin for
# comparison, and 5.6 goes to /usr/local (first in PATH). The tarball is pinned
# by SHA-256 (its OpenPGP signature, by the maintainer's key C60CFE9F...E253B252,
# was checked when the hash was recorded). Two small fixes for 7.3:
#  - the autoconf probes compile without KBUILD_MODNAME, which the allocation
#    profiling macros (CONFIG_MEM_ALLOC_PROFILING) now need: add one, or every
#    probe that includes <linux/percpu.h> silently fails;
#  - task_euid() is no longer in <linux/cred.h>: define it from task_cred_xxx().
ARG STAP_VERSION=5.6
ARG STAP_SHA256=29c4a53481591faf2f30086a16a58cadd8a963d540c0b0f10ec464a99003d93c
RUN set -e; apt-get update; \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends libboost-dev; \
    cd /tmp; curl -fsSLO https://sourceware.org/ftp/systemtap/releases/systemtap-$STAP_VERSION.tar.gz; \
    echo "$STAP_SHA256  systemtap-$STAP_VERSION.tar.gz" | sha256sum -c -; \
    tar xf systemtap-$STAP_VERSION.tar.gz; cd systemtap-$STAP_VERSION; \
    sed -i 's/-DKBUILD_BASENAME=/-DKBUILD_MODNAME=\\\\\\"stap_autoconf\\\\\\" -DKBUILD_BASENAME=/' buildrun.cxx; \
    sed -i '/^#include "linux\/stap_fs.h"$/a #if !defined(task_euid) \&\& !defined(STAPCONF_TASK_UID)\n#define task_euid(t) (task_cred_xxx((t), euid))\n#endif' runtime/linux/task_finder2.c; \
    grep -q 'KBUILD_MODNAME=' buildrun.cxx; grep -q 'define task_euid' runtime/linux/task_finder2.c; \
    ./configure --prefix=/usr/local --disable-docs --disable-refdocs --disable-htmldocs \
        --without-nss --without-avahi --without-java --without-rpm --without-python2-probes \
        --without-python3-probes --disable-server --disable-virt python3=/usr/bin/python3 >/tmp/stap-conf.log; \
    make -s -j"$(nproc)" >/tmp/stap-build.log 2>&1 || { tail -40 /tmp/stap-build.log; exit 1; }; \
    make -s install >/dev/null; cd /; rm -rf /tmp/systemtap-* /tmp/stap-*.log /var/lib/apt/lists/*; \
    /usr/local/bin/stap -V 2>&1 | head -1
