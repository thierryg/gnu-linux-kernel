<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 40-usb-bulk: generic USB driver with bulk URBs

`sdkbulk.c` binds to a vendor-specific interface with one bulk IN and one bulk
OUT endpoint (1209:0001, the configfs `loopback` gadget on `dummy_hcd` in the
lab) and exposes `/dev/sdkbulkN`: asynchronous anchored OUT URBs with a
counting semaphore, one coherent IN buffer, kref lifetime, disconnect while
files are open, autosuspend, suspend/resume, pre/post_reset, sysfs counters.
`bench/` is the USB test bench shared by 40-45 (`usb-lib.sh`: dummy_hcd +
configfs gadgets, usbmon; `usb-tree.sh`; `urb-errors.sh`).
`user/testusb` is the kernel's `tools/usb/testusb.c`, run against usbtest.

Real hardware: put your VID:PID (and interface class) in `sdkbulk_ids[]`,
check the endpoint layout in probe(), and add the device protocol (vendor
control requests with `usb_control_msg()`) in place of the raw byte pipe.
If the device has an interrupt IN endpoint, keep one URB permanently
submitted (resubmit in the completion, kill in suspend/disconnect).
