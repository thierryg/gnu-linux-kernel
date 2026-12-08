# 58-power: regulator, power supply, thermal

- `vreg.c`: LDO regulator provider. `regulator_desc` with two linear ranges and
  register fields; every `regulator_ops` callback is a regmap helper of the
  core. debugfs `fault` raises an over-current event to the consumers.
- `vreg_consumer.c`: consumer of supply `vdd`: enabled in runtime_resume,
  disabled in runtime_suspend; sysfs `busy`, `microvolts`, `events`; notifier.
- `vbat.c`: power_supply battery + mains adapter (`supplied_to`,
  `external_power_changed`, writable properties, uevents).
- `vthermal.c`: thermal zone with passive/hot/critical trips, `should_bind`,
  a "vfan" cooling device, step_wise governor; sysfs `sim_temp`.
- `power_board.c`: board code; regulator constraints as `regulator_init_data`.
- Real hardware: replace the regmap callbacks by `devm_regmap_init_i2c()`, take
  constraints from DT (`regulator-min-microvolt`, ...), read the fuel gauge
  registers in `get_property`, and register the zone with
  `devm_thermal_of_zone_register()` on DT systems.
- Each module is built only if its framework is enabled (`CONFIG_REGULATOR`,
  `CONFIG_POWER_SUPPLY`, `CONFIG_THERMAL`).
