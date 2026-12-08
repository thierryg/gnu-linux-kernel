# 63-mfd: multi-function device

- `vmfd_core.c`: the chip driver: one regmap (cache + volatile registers)
  shared by all functions, chip-ID check, a linear irq_domain whose irq_chip
  uses `irq_bus_lock`/`irq_bus_sync_unlock` (slow bus) and nested threaded
  handlers, cells created with `devm_mfd_add_devices()`, regcache-based PM.
- Cells: `vmfd_gpio.c` (gpio_chip, can_sleep), `vmfd_led.c` (LED class,
  blocking brightness), `vmfd_hwmon.c` (temp1_input/max/max_alarm with an
  alarm IRQ), `vmfd_extcon.c` (USB cable detection, extcon provider).
- `vmfd_board.c`: creates the chip; on real hardware it is an I2C/SPI client
  (DT snippet in the file) and the regmap comes from `devm_regmap_init_i2c()`.
- debugfs /sys/kernel/debug/vmfd/{temp,vbus,gpio_in} simulates the outside world.
- With `CONFIG_REGMAP_IRQ`, `devm_regmap_add_irq_chip()` replaces the hand-made
  irq_chip; with `CONFIG_GPIO_REGMAP`, `devm_gpio_regmap_register()` replaces
  the GPIO cell's callbacks.
