# 56-led: LED class, LED trigger, backlight

- `vled.c`: 4-channel LED controller behind a "slow bus":
  `brightness_set_blocking`, `brightness_get`, hardware `blink_set` with
  rounding and software fallback, one LED per firmware child node (name
  composed from `color`/`function`, `linux,default-trigger`,
  `max-brightness` read by the core), `LED_CORE_SUSPENDRESUME`, debugfs
  `regs`.
- `ledtrig_sdk.c`: the `sdk-pulse` trigger: activate/deactivate, per-LED
  data and sysfs attributes (`pulse`, `period_ms`, `count`).
- `vbacklight.c`: backlight class driver (`update_status`,
  `get_brightness`, `BL_CORE_SUSPENDRESUME`, raw type).
- `vled_board.c`: software nodes (parent + child nodes) replacing the DT
  snippet in its header.
- Real hardware: an I2C/SPI LED chip with a regmap (see `leds-pca963x.c`,
  `leds-lp55xx`); for PWM-dimmed backlights use `pwm_bl.c` instead of a
  custom backlight driver.
