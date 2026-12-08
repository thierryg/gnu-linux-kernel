# 53-hwmon: hwmon driver with hwmon_chip_info

- `vhwmon.c`: `devm_hwmon_device_register_with_info()` with channel tables
  for chip (`update_interval`), two temperatures (input, max, max_hyst, crit,
  max_alarm, label), one fan (input, min, min_alarm) and one PWM (pwm1,
  pwm1_enable manual/automatic). `->is_visible()` sets modes, `->read()`,
  `->read_string()`, `->write()` validate and clamp; alarms with hysteresis
  are pushed with `hwmon_notify_event()` (poll() + uevent). The hwmon core
  serializes the callbacks (since 6.18); debugfs code takes `hwmon_lock()`.
  Runtime PM: resumed per access, autosuspend 200 ms.
- `user/hwmon_dump.c`: a tiny `sensors`, and a poll()-based alarm waiter.
- Real hardware: make it an `i2c_driver` with an `i2c_device_id` +
  `of_device_id` table, read registers through regmap (with a register
  cache for limits), and register thermal zones with `HWMON_C_REGISTER_TZ`.
