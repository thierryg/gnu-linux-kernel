# 57-pwm: PWM controller (waveform callbacks) + consumer

- `vpwm.c`: 4-channel PWM chip, 10 MHz tick, 16-bit registers;
  `devm_pwmchip_alloc()`, the four waveform callbacks (rounding rules of
  6.13), `request`/`free` driving runtime PM with autosuspend, debugfs `regs`.
  The core derives sysfs export, `pwm_apply_might_sleep()` and the
  `/dev/pwmchipN` character device from them.
- `vpwm_consumer.c`: a buzzer: `devm_pwm_get()`, `pwm_init_state()`,
  `pwm_set_relative_duty_cycle()`, `pwm_apply_might_sleep()`; sysfs
  `tone_hz`/`volume`.
- `vpwm_board.c`: adds the two DT nodes at run time with an OF changeset
  (PWM has no software-node lookup and `pwm_add_table()` is not exported).
- `user/pwm_cdev.c`: `PWM_IOCTL_REQUEST`, `ROUNDWF`, `SETEXACTWF`,
  `SETROUNDEDWF`, `GETWF`, `FREE`.
- Real hardware: get the input clock (`devm_clk_get_enabled()`) and compute
  ticks from `clk_get_rate()`; write PERIOD/DUTY through shadow registers;
  for hardware without offset support implement `.apply`/`.get_state`.
