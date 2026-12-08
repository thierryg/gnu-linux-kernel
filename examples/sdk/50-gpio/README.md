# 50-gpio: GPIO controller (provider) + consumer

- `vgpio.c`: platform driver registering a `gpio_chip` (8 lines, named, get/set
  multiple, `to_irq`) and its own interrupt controller (immutable `irq_chip` +
  linear `irq_domain`, edge triggers, `gpiochip_reqres_irq`). Runtime PM: the
  controller is active only while a line is requested. debugfs `inject`
  drives the inputs from "outside" and raises edge interrupts from an irq_work.
- `vgpio_consumer.c`: consumer bound through firmware properties
  (`button-gpios`, `led-gpios`), threaded IRQ on both edges, sysfs `presses`/`led`.
- `vgpio_board.c`: software nodes + platform devices (the DT snippet is in the
  file header). On a DT/ACPI platform, delete it and write the binding instead.
- `user/gpio_edge.c`: raw GPIO v2 character-device ioctls (edge events).
- Real hardware: map the registers (`devm_platform_ioremap_resource`), replace
  the `regs` bit operations by register accesses, request the parent IRQ and
  call `generic_handle_domain_irq()` for each pending bit (or use
  `gpio_irq_chip`/`GPIOLIB_IRQCHIP` or `gpio-regmap` when they fit).
