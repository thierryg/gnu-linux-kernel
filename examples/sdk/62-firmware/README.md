# 62-firmware: firmware loading, device description

- `vfw.c`: async `request_firmware_nowait()` at probe, optional file with
  `firmware_request_nowarn()`, synchronous `request_firmware()` from sysfs
  `load`, image validation (header, length, CRC-32), firmware upload
  (`firmware_upload_register()`, /sys/class/firmware/vfw-flash) when
  `CONFIG_FW_UPLOAD` is set. `MODULE_FIRMWARE()` lists the files.
- `vprop.c`: reads its configuration with `device_property_*()`, so it binds
  identically from DT, ACPI (`_HID` or PRP0001) or a software node.
- `fw_board.c`: creates `vfw` and a `vprop.0` described by a software node.
- `vprop_overlay.c` + `vprop-overlay.dtso`: applies a DT overlay at run time
  (`of_overlay_fdt_apply()`) on x86 and creates the platform device.
- `user/mkvfw.c` builds images; `user/mkdtbo.py` writes the .dtbo when `dtc`
  is not installed. The test points `firmware_class.path` at `./fw`.
