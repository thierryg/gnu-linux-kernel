<!-- SPDX-License-Identifier: BSD-3-Clause -->
# A Linux Driver Development Kit (kernel 7.3)

Part XII of *The GNU/Linux Kernel: Drivers and Network Stack* (December 2026 edition)
describes this tree. Every `NN-name/` directory is a complete, commented, tested
driver TEMPLATE: copy one to start a real driver.

## Layout

| Path | Content |
|------|---------|
| `Makefile` | `make` builds every driver; `make 10-uart` or `make uart` builds one; `KDIR ?= /opt/linux` |
| `run.sh` | builds each driver (W=1, warnings are failures) and tests it in its own lab VM; writes `results/sdk-NN-name.txt` |
| `test-lib.sh` | helpers sourced by every `test.sh` (`run`, `try`, `check`, `sdk_begin`, `sdk_end`) |
| `new-driver.sh` | `new-driver.sh TYPE NAME [DIR]`: copies a template and renames its prefix |
| `NN-name/Makefile` | Kbuild part (`obj-m += ...`) and a `user` target; `all: modules user` |
| `NN-name/*.c, *.rs` | the driver (GPL-2.0) |
| `NN-name/user/*.c` | user-space test programs (BSD-3-Clause) |
| `NN-name/test.sh` | runs inside the VM as root, from `/work/examples/sdk` |
| `NN-name/qemu.opts` | optional extra QEMU options (one line) |
| `NN-name/cmdline` | optional extra kernel parameters (one line) |
| `NN-name/vms` | optional, instead of the two above: several boots, `NAME;QEMU OPTS;KERNEL PARAMS` per line (`$SDK_VM` = NAME in test.sh) |

## Usage

```sh
# from the repository root, in the lab image
cd ~/Downloads/CV/Documents/gnu-linux-kernel
tar c lab examples/sdk | docker run --rm -i --device /dev/kvm -e VM_CPUS=2 -e VM_MEM=1G \
    lab/kernel:7.3 sh -c 'tar x && sh examples/sdk/run.sh -t' | tar x
# one driver, by hand, inside the container
make -C examples/sdk/20-pci-edu KDIR=/opt/linux
lab/vm.sh -q "$(cat examples/sdk/20-pci-edu/qemu.opts)" "cd /work/examples/sdk && sh 20-pci-edu/test.sh"
# a new driver from a template
examples/sdk/new-driver.sh pci-edu mydev /work/mydev && make -C /work/mydev
```

## Catalog

| Dir | Subsystem | Shows | Tested against |
|-----|-----------|-------|----------------|
| 00-template-platform | platform driver: OF/ACPI/platform IDs, device properties, regmap with cache, threaded IRQ, runtime PM with autosuspend, sysfs + debugfs | driver core, regmap, genirq (`irq_sim`), runtime PM | board module with a software node; sysfs, debugfs regmap view, runtime_status, unbind/bind |
| 01-template-misc | misc character device: FIFO, blocking and non-blocking I/O, poll, ioctl (UAPI header), sysfs | misc (`misc_register`), kfifo | shell + `user/sdkmisc_test` |
| 10-uart | UART pair joined by a null-modem cable (or loopback): baud-rate timing, framing errors, break, modem lines | serial_core (`uart_driver`, `uart_ops`) | stty/cat, `user/sdkuart_test` (termios, TIOCMIWAIT, CRTSCTS, throughput) |
| 11-serdev | serdev client for a line-protocol sensor; DT node added at run time on x86 | serdev, `of_changeset` | 10-uart port + `user/serdev_sim` at the other end |
| 12-parport | parport client: `/dev/sdkpp`, STROBE bit-bang, status lines | parport (`parport_driver`, `parport_register_dev_model`) | QEMU `isa-parallel` to a file; ppdev `user/ppdev_test` sharing the port |
| 20-pci-edu | complete PCI driver: managed BAR, MSI/INTx, coherent + streaming DMA, mmap, kref lifetime, runtime PM, error handlers | PCI core, DMA API | two QEMU `edu` functions; `user/sdkedu_test`, unbind with an open file, remove/rescan |
| 21-uio | UIO kernel stub (faux device, two maps, custom IRQ); `uio_pci_generic` user-space driver | UIO | `user/uio_sdk_test`, `user/uio_edu` on QEMU `edu` |
| 22-vfio | user-space PCI driver (no module): BAR mmap, MSI eventfd, IOMMU DMA, reset | VFIO type1 and no-IOMMU | two VMs (q35 + intel-iommu, noiommu); `user/vfio_edu`, DMAR fault on an unmapped IOVA |
| 23-rust-pci | PCI driver in Rust: typed BAR, coherent DMA, polled factorial and DMA | Rust `kernel::pci`, `kernel::dma` | QEMU `edu`; probe log, unbind/bind |
| 24-rust-misc | misc device in Rust: per-open session, read/write_iter, ioctl | Rust `kernel::miscdevice` | shell + `user/sdk_rust_misc_test` |
| 30-i2c | I2C sensor client: regmap, hwmon, runtime PM with register cache | I2C core, regmap-i2c, hwmon | `i2c-stub` + i2c-tools, `user/i2c_smbus` |
| 31-spi | SPI controller with emulated chips + regmap protocol driver | SPI core (`spi_controller`, `spi_driver`), regmap-spi | sysfs, regmap debugfs, spidev via driver_override, `user/spidev_test` |
| 32-can | CAN controller on a virtual bus: bit timing, echo, ACK errors, bus-off, restart | CAN device framework (`can-dev`), SocketCAN | iproute2, can-utils, `user/can_test` (filters, burst rate) |
| 33-mtd | NOR-like raw flash with partitions and erase counters | MTD (`mtd_info`), faux bus | `user/mtd_nor_test`, mtd-utils, mtdblock, UBI |
| 40-usb-bulk | generic USB interface driver: char device, async anchored bulk OUT URBs, coherent bulk IN buffer, kref lifetime, autosuspend, pre/post_reset; USB test bench (`bench/`) | usbcore (`usb_driver`, `usb_register_dev`) | configfs `Loopback` gadget on dummy_hcd (1209:0001): `user/sdkbulk_loop`, usbmon, `usbreset`; usbtest + `testusb` on gadget zero for comparison |
| 41-usb-hid | HID driver: report_fixup, input_mapping, raw_event, event, output/feature reports, sysfs | HID core (`hid_driver`) over usbhid or uhid | uhid emulator `user/sdkhid_uhid`, configfs f_hid gadget (1209:0005), QEMU usb-kbd/usb-tablet; `user/sdkhid_events`, `user/sdkhid_hidraw` |
| 42-usb-serial | USB-to-serial adapter: termios, modem lines, receive decoding, per-port sysfs | usb-serial core (`usb_serial_driver`, generic helpers) | configfs `gser` gadget (1209:0002): `/dev/ttyUSB0` <-> `/dev/ttyGS0`, `user/sdkserial_xfer` (termios), stty |
| 43-usb-net | USB Ethernet (CDC ECM host side): RX URB ring of skbs, TX flow control, interrupt notifications, packet filter, ethtool | usbcore + netdev (no usbnet) | configfs `ecm` gadget (1209:0003), gadget netdev in a netns: ping, iperf3, promiscuous mode, down/up, unplug while up |
| 44-usb-gadget | gadget function driver: bulk + interrupt endpoints, ep0 vendor requests, configfs attributes; FunctionFS user-space function | composite / configfs (`usb_function`), FunctionFS | composite gadget (1209:0004) with both functions; host side `user/sdkgadget_host` (usbdevfs) |
| 45-usb-userspace | user-space USB drivers (no module): enumeration, Bulk-Only Transport with sync and async URBs, kernel-driver detach/reattach; libusb variant | usbdevfs (`/dev/bus/usb`), libusb-1.0; usb-storage | configfs `mass_storage` gadget (1209:0007) backed by a file: `/dev/sdX` I/O, `user/sdkuusb_list`, `user/sdkuusb_bot`, `user/sdkuusb_libusb` |
| 50-gpio | GPIO controller + consumer (platform) | gpiolib (`gpio_chip`), genirq (`irq_domain`, immutable `irq_chip`), software nodes, runtime PM | libgpiod tools, raw GPIO v2 ioctls (`gpio_edge`), consumer IRQ via debugfs injection, runtime_status |
| 51-input | keypad (IRQ-style, remappable keymap, LED, EV_REP) + polled joystick; uinput client | input core (`input_dev`, input-poller), evdev, uinput | `evdump` (EVIOC* ioctls), inhibit + runtime PM, poll interval, `uinput_demo` |
| 52-iio | 3-axis accelerometer + temperature, triggered buffer | IIO core, triggered buffer, configfs hrtimer sw trigger | sysfs raw/scale/offset/sampling_frequency, `iio_read` on `/dev/iio:deviceN`, runtime PM |
| 53-hwmon | temperature x2 / fan / PWM sensor chip | hwmon (`hwmon_chip_info`, `devm_hwmon_device_register_with_info`) | `hwmon_dump` (sensors-like + poll() on alarms), limits, pwm modes, runtime PM |
| 54-watchdog | watchdog timer (hrtimer-backed counter, pretimeout, reset cause) | watchdog core (`watchdog_device`, `watchdog_ops`) | `wdt_test` WDIOC_* ioctls, magic close, expiry, wdctl, sysfs class |
| 55-rtc | real-time clock (32-bit counter + alarm comparator, calibration) | RTC class (`rtc_class_ops`, two-step registration) | `rtc_test` ioctls (time, alarm, UIE), busybox hwclock, rtcwake, sysfs |
| 56-led | 4-channel LED controller (blocking bus, hw blink), custom trigger, backlight | LED class + triggers, backlight class | sysfs: brightness, timer/heartbeat/pattern triggers, `sdk-pulse` trigger, bl_power |
| 57-pwm | 4-channel PWM controller (waveform callbacks) + buzzer consumer | PWM core (`pwm_chip`, waveform ops), DT nodes added with an OF changeset | sysfs export, consumer sysfs, `/dev/pwmchipN` ioctls (`pwm_cdev`), runtime PM |
| 58-power | regulator provider + consumer, battery/charger, thermal zone + fan | regulator core (regmap helpers), power_supply class, thermal core (step_wise) | sysfs class files, uevents (udevadm monitor), runtime PM of the consumer |
| 59-alsa | sound card: PCM playback + capture (hrtimer "DMA"), mixer control, procfs | ALSA core (`snd_card`, `snd_pcm_ops`, managed buffers, `snd_kcontrol`) | `user/pcmtest` (raw control and PCM ioctls), `/proc/asound` |
| 60-v4l2 | video capture: test-pattern generator thread, BRIGHTNESS/HFLIP controls | V4L2 + videobuf2 vmalloc + control framework | `user/vidtest` (QUERYCAP, S_FMT, REQBUFS, mmap, QBUF/DQBUF, S_CTRL), `dd` read() |
| 61-drm | display: atomic KMS plane/CRTC/encoder/connector, GEM shmem, vblank timer | DRM/KMS atomic helpers, GEM shmem, DRM vblank timer | `user/kmstest` (dumb buffers, ADDFB2, SETCRTC, PAGE_FLIP events), sysfs checksum |
| 62-firmware | firmware-loading device, firmware upload, property-driven device | firmware loader (sync, nowait, nowarn, fw_upload), unified device properties, software nodes, OF overlays | sysfs load/fw_version, /sys/class/firmware upload, overlay applied on x86 |
| 63-mfd | multi-function chip + GPIO, LED, hwmon, extcon cells | MFD core, regmap (cache), irq_domain with nested threaded IRQs, extcon | libgpiod tools, LED/hwmon/extcon sysfs, debugfs fault injection, /proc/interrupts |

## Conventions of every template

- All identifiers, files and device names start with the module name (the
  generator's prefix); `dev_*()` logging only; `devm_*()` for every resource that
  has a managed variant; every error path is unwound; no warning with `W=1`.
- A comment above every callback says who calls it, in which context (process,
  atomic, IRQ), with which locks held, and what it must return.
- Locking is documented next to the data it protects.
- Power management: `pm_sleep_ptr()` / `pm_ptr()` with `DEFINE_*_DEV_PM_OPS`
  (no `#ifdef CONFIG_PM`), runtime PM where the hardware can idle.
- `MODULE_DEVICE_TABLE()` for every ID table, so udev autoloads the module.
