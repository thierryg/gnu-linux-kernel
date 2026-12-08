<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 44-usb-gadget: the device side (gadget function, FunctionFS, configfs)

`sdkgadget.c` is a `usb_function` driver registered with
`DECLARE_USB_FUNCTION_INIT()`: configfs creates instances
(`functions/sdkgadget.NAME`, attributes `buflen`, `qlen`), the composite
core calls bind/set_alt/disable/setup/suspend/resume. Data path: bulk OUT
-> processing (echo or upper case) -> bulk IN, an interrupt IN status
endpoint, and two vendor requests on ep0.
`user/sdkgadget_ffs.c` implements a function in user space with
FunctionFS (descriptors + strings written to ep0, ep0 events, ep1/ep2 I/O).
`test.sh` builds one composite gadget from both and tests it from the host
side with `user/sdkgadget_host.c` (usbdevfs: claim, control, bulk,
interrupt transfers).

Real hardware: same configfs script, with the board's UDC name
(`ls /sys/class/udc`: e.g. `fe980000.usb` for dwc2) instead of `dummy_udc.0`,
and your own VID:PID.
