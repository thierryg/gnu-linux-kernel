# 51-input: input_dev drivers (keypad + polled joystick) and uinput

- `vinput.c`: one platform device registering two input devices with
  `devm_input_allocate_device()`:
  - "vinput keypad": interrupt-style key reporting (`MSC_SCAN` + `EV_KEY`),
    remappable keymap (`keycode`/`keycodemax`, EVIOCSKEYCODE), `EV_REP`,
    Caps Lock LED through `->event()`, `open`/`close` driving runtime PM;
  - "vinput joystick": polled with `input_setup_polling()` (sysfs `poll`,
    `min`, `max`), two `EV_ABS` axes with fuzz/flat, `BTN_TRIGGER`.
  debugfs `key` and `joy` play the role of the hardware.
- `user/evdump.c`: a minimal evtest (EVIOCGNAME/ID/BIT/ABS/KEYCODE_V2/REP, LED
  write, event read). `user/uinput_demo.c`: an input device created from user
  space with UI_DEV_SETUP/UI_ABS_SETUP (needs CONFIG_INPUT_UINPUT).
- Real hardware: read the scancode in a threaded IRQ handler (I2C keypad
  controller), build the keymap from the `linux,keymap` property
  (`matrix_keypad_build_keymap()`) or use `sparse_keymap_setup()`; for GPIO
  buttons use the generic `gpio-keys` driver instead of writing one.
