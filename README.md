# The GNU/Linux Kernel: Drivers and Network Stack

Two French talks by Thierry GAYET, translated into US technical English, merged into
one document, corrected, and updated to Linux 7.3/7.4 (December 2026). The two talks are
*Formation Linux : noyau et drivers* (about 2010, kernel 2.6.32, 389 slides) and
*Étude de la stack réseau sous GNU Linux* (OSP005, 2007, 75 slides).

Every example in the document is built and run on kernel 7.3.8 in a reproducible lab.
Every output quoted in the text comes from those runs (`results/`).

| | |
|---|---|
| Source of the document | [`docs/gnu-linux-kernel.md`](docs/gnu-linux-kernel.md) |
| PDF | `docs/gnu-linux-kernel.pdf` (built by `make pdf`) |
| Original talks | [`docs/original/`](docs/original/) |

## Contents

| Part | Subject | Examples |
|---|---|---|
| I | History, development process, versions, licensing | `examples/10-kernel` |
| II | Getting, configuring, building, installing; DKMS, akmods, kmod/KMP and other packaging formats; livepatch | `examples/20-build` |
| III | Booting: firmware, UEFI/Secure Boot, boot loaders, initramfs, init | `examples/30-boot` |
| IV | Architecture: tree, VFS, processes and scheduling, memory, system calls | `examples/40-arch` |
| V | Writing kernel code: style, modules, symbol export, device model, Rust | `examples/50-modules` |
| VI | Drivers: character, block, PCI, USB, TTY, /dev and udev | `examples/60-drivers` |
| VII | Kernel services: threads, locking, time, deferred work, IRQs, I/O, DMA, procfs/sysfs | `examples/70-services` |
| VIII | Debugging: printk, oops, KASAN/KFENCE/UBSAN, ftrace in depth, memory leaks, perf, SystemTap, drgn, kgdb | `examples/80-debug` |
| IX | The network stack: NIC drivers, sk_buff, NAPI/GRO, netfilter and nftables, routing, IPv6, sockets, tuning | `examples/90-netdev`, `examples/91-netstack` |
| X | Network programming in user space: C, C++, Go, Rust, Python 3 | `examples/95-netprog` |
| XI | eBPF and bpftrace: bpftrace, BCC, libbpf/CO-RE, XDP, tc, LSM, sched_ext | `examples/92-ebpf` |
| XII | A driver development kit: 34 tested driver templates | `examples/sdk` |
| A, B | Corrections to the original slides; references | |

Each part ends with a timeline of the features of its domain from 2.6.32 to 7.4.

## The driver development kit (`examples/sdk`)

Each `NN-name/` directory is a complete driver template. It has a Makefile, a `test.sh`
that runs in the lab VM, user-space test programs and a README. `new-driver.sh` copies a
template under a new name. See [`examples/sdk/README.md`](examples/sdk/README.md).

| Group | Templates |
|---|---|
| Templates | platform driver (regmap, IRQ, runtime PM), misc character device |
| Serial and parallel | UART (serial_core), serdev, parport/ppdev |
| PCI | PCI with MSI and DMA (QEMU `edu`), UIO, VFIO, Rust PCI, Rust misc |
| Buses | I2C, SPI, CAN, MTD |
| USB | bulk, HID, usb-serial, CDC ECM network, gadget function and FunctionFS, user-space usbdevfs/libusb |
| Classes | GPIO, input, IIO, hwmon, watchdog, RTC, LED/backlight, PWM, regulator/power supply/thermal, ALSA, V4L2, DRM/KMS, firmware loader, MFD |

## Reproducing

You need Docker, ideally with `/dev/kvm`, and about 25 GB of disk space.

```sh
make lab-image                 # Debian 13 + tools + kernel 7.3.8 built twice (Rust; KASAN)
make lab                       # run every example, refresh results/ (several hours)
make lab EX="60-drivers sdk"   # only some examples
make shell                     # shell in the image; then: lab/vm.sh sh
make pdf                       # docs/gnu-linux-kernel.md -> docs/gnu-linux-kernel.pdf
make lint                      # shellcheck the scripts
```

Building the PDF needs pandoc 2.9 or later, Graphviz, and Chrome/Chromium or WeasyPrint.
`docs/build-pdf.sh` replaces each `<!-- include-code: LANG PATH -->` directive with the
file it names, so the listings in the PDF are the code that was run.

The `lab/` directory holds the build environment:

| File | Role |
|---|---|
| `lab/Dockerfile` | the image `lab/kernel:7.3`: tools, kernel `/opt/linux` and `/opt/linux-kasan` |
| `lab/kernel.fragment` | the lab kernel configuration, merged on top of the virtme-ng defaults |
| `lab/config-check.sh` | lists fragment options that Kconfig dropped |
| `lab/vm.sh` | boots the lab kernel under QEMU/KVM with virtme-ng and runs a command |
| `lab/run-all.sh` | runs every `examples/*/run.sh` and writes `results/` |

Timings in `results/` come from a virtual machine on a shared host, with a debug kernel.
They show orders of magnitude, not benchmarks.

## Licenses

| Content | License |
|---|---|
| Text of the document | CC BY-SA 4.0 |
| Kernel code (modules, drivers) | GPL-2.0 |
| User-space code and scripts | BSD-3-Clause |

Each source file carries an `SPDX-License-Identifier` line.
