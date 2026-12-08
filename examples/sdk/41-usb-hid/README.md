<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 41-usb-hid: HID driver (struct hid_driver)

`sdkhid.c` drives the "SDK macro pad" (1209:0005, descriptor in
`user/sdkhid_desc.h`): `report_fixup` repairs a wrong Logical Minimum,
`input_mapping` maps the buttons to media keys, `input_configured` renames
the input device, `raw_event` parses a vendor report, `event` inverts the
dial on demand, sysfs files use output (`leds`) and feature (`mode`)
reports via `hid_hw_output_report()` / `hid_hw_raw_request()`; PM hooks.
It is transport-independent: the test runs it over uhid
(`user/sdkhid_uhid.c`), then over USB with a configfs f_hid gadget on
dummy_hcd, and shows QEMU's usb-kbd/usb-tablet on hid-generic.
`user/sdkhid_events.c` (mini evtest), `user/sdkhid_hidraw.c` (hidraw ioctls).

Real hardware: put the device's VID:PID in `sdkhid_ids[]`, dump its report
descriptor (`/sys/bus/hid/devices/*/report_descriptor`, `hid-decode`,
`usbhid-dump`), and only add the callbacks the generic path gets wrong.
For pure quirk fixes, a HID-BPF program (6.3+) may replace a kernel driver.
