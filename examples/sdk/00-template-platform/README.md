<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 00-template-platform: platform driver template

`sdkplat.c` is the base template for any memory-mapped SoC/ACPI peripheral: OF, ACPI and
name match tables, `device_property_*()`, regmap with a cache, threaded IRQ, wait queue,
sysfs attributes via `dev_groups`, debugfs, runtime PM with autosuspend and system sleep,
all resources managed (`devm_*`). `sdkplat_board.c` plays the board: it declares the device
with a software node and a simulated interrupt line (`irq_domain_create_sim()`).

To adapt to real hardware: delete the "simulated hardware" section, map the registers with
`devm_platform_ioremap_resource()` + `devm_regmap_init_mmio()`, describe the device in the
device tree (`compatible = "vendor,device"`, `reg`, `interrupts`, properties) or ACPI, add
clocks/resets/regulators with `devm_clk_get_enabled()`, `devm_reset_control_get_exclusive()`,
`devm_regulator_get_enable()`, and write the binding in `Documentation/devicetree/bindings/`.
Start a copy with `../new-driver.sh template-platform mydev`.
