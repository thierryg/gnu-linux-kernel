# 55-rtc: real-time clock on the RTC class

- `vrtc.c`: platform driver with a 32-bit seconds counter, an alarm
  comparator (a timer_list calling `rtc_update_irq()`) and a calibration
  register (`offset`, ppb). Two-step registration
  (`devm_rtc_allocate_device()` + `devm_rtc_register_device()`), `range_max`,
  feature bits, wake-up source. The core emulates update interrupts with the
  alarm.
- `user/rtc_test.c`: `RTC_PARAM_GET`, `RTC_RD_TIME`/`RTC_SET_TIME`,
  `RTC_WKALM_SET` + blocking `read()`, `RTC_UIE_ON`.
- Real hardware: an `i2c_driver` with a regmap; BCD conversion with
  `bcd2bin()`/`bin2bcd()`; request the alarm IRQ between allocate and
  register; `enable_irq_wake()` in suspend; return `-EINVAL` from
  `read_time` when the oscillator-stop flag is set.
