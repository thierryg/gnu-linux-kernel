# 54-watchdog: watchdog timer on the watchdog core

- `vwdt.c`: platform driver registering a `watchdog_device`. The hardware
  counter is emulated by two hrtimers: expiry (logs "the board would reset
  now", or really restarts with `reset_on_expiry=1`) and pretimeout (calls
  `watchdog_notify_pretimeout()`). A reset cause survives rebind and is
  reported as `WDIOF_CARDRESET` in `bootstatus`. Extra sysfs attributes
  `expirations` and `pings` through `wdd->groups`.
- `user/wdt_test.c`: WDIOC_* ioctls (info, keepalive, timeout, pretimeout,
  timeleft, DISABLECARD), magic close and an unexpected close.
- Real hardware: replace the hrtimers by register writes (reload/kick
  register, timeout prescaler); set `max_hw_heartbeat_ms` if the hardware
  timeout is short (the core then pings for user space); set
  `WDOG_HW_RUNNING` in probe if the bootloader left it running; implement
  `.restart` if the watchdog is the board's reset path.
