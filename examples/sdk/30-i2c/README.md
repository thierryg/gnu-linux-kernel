<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 30-i2c: I2C client driver (regmap + hwmon + runtime PM)

`sdki2c.c` drives a temperature sensor at 0x48 (emulated by `i2c-stub`): I2C/OF/ACPI ID
tables, single-argument `probe()`, functionality check, WHO_AM_I check, `devm_regmap_init_i2c()`
with a cache, a hwmon device (`temp1_input`, `temp1_max`), runtime PM that puts the chip in
SHUTDOWN after 1 s and restores cached registers with `regcache_sync()`. The test
instantiates the device with `new_device`, shows a failing probe, and uses i2c-tools and
`user/i2c_smbus.c` (raw `I2C_SMBUS` ioctl) next to the driver.

For real hardware: a DT node `sensor@48 { compatible = "example,sdki2c"; reg = <0x48>; }`
under the I2C controller (or ACPI `I2cSerialBusV2`), `interrupts` for the alarm, a
`vdd-supply` with `devm_regulator_get_enable()`.
