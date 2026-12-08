// SPDX-License-Identifier: GPL-2.0
/*
 * gpiosim_irq.c - a real interrupt without real hardware: a threaded IRQ
 * handler on a line of a gpio-sim chip (CONFIG_GPIO_SIM, created through
 * configfs). Writing "pull-up"/"pull-down" to the line's sysfs "pull"
 * attribute changes the input level and fires the edge interrupt.
 *
 *   insmod gpiosim_irq.ko label=svc-bank line=0
 *   cat /sys/module/gpiosim_irq/parameters/hard_count
 *
 * Without Device Tree or ACPI, a machine (or board) file tells the GPIO core
 * which line a device uses with a gpiod_lookup_table; the consumer then calls
 * gpiod_get() like any DT-based driver would. The hard handler (hardirq
 * context) timestamps and counts and returns IRQ_WAKE_THREAD; the threaded
 * handler, a SCHED_FIFO kthread named irq/<N>-gpiosim-svc, does the rest in
 * process context.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/ktime.h>
#include <linux/sched.h>

static char *label = "svc-bank";
module_param(label, charp, 0444);
MODULE_PARM_DESC(label, "label of the gpio chip (gpio-sim bank label)");
static uint line;
module_param(line, uint, 0444);
MODULE_PARM_DESC(line, "line offset in the chip");
static uint hard_count, thread_count;
module_param(hard_count, uint, 0444);
module_param(thread_count, uint, 0444);

static struct gpiod_lookup_table svc_lookup = {
	.dev_id = "gpiosim-svc",		/* matches dev_name() below */
	.table = {
		/* key (chip label) and line are patched from the parameters */
		GPIO_LOOKUP("svc-bank", 0, "sim", GPIO_ACTIVE_HIGH),
		{ }
	},
};

static struct platform_device *pdev;
static struct gpio_desc *desc;
static int irq;
static ktime_t last_hard;

static irqreturn_t sim_hardirq(int irq, void *dev_id)
{
	/* top half: hard interrupt context, no sleeping, keep it short */
	last_hard = ktime_get();
	WRITE_ONCE(hard_count, hard_count + 1);
	return IRQ_WAKE_THREAD;
}

static irqreturn_t sim_thread(int irq, void *dev_id)
{
	/* bottom half in a kthread: may sleep, take mutexes, use _cansleep */
	s64 delay = ktime_to_ns(ktime_sub(ktime_get(), last_hard));
	int value = gpiod_get_value_cansleep(desc);

	thread_count++;
	pr_info("gpiosim_irq: irq %d: level %d, %s (SCHED_FIFO %d) "
		"ran %lld ns after the hard handler\n",
		irq, value, current->comm, current->rt_priority, delay);
	return IRQ_HANDLED;
}

static int __init gpiosim_irq_init(void)
{
	struct irq_data *d;
	int ret;

	svc_lookup.table[0].key = label;
	svc_lookup.table[0].chip_hwnum = line;
	gpiod_add_lookup_table(&svc_lookup);

	pdev = platform_device_register_simple("gpiosim-svc", PLATFORM_DEVID_NONE,
					       NULL, 0);
	if (IS_ERR(pdev)) {
		ret = PTR_ERR(pdev);
		goto err_table;
	}
	desc = gpiod_get(&pdev->dev, "sim", GPIOD_IN);	/* "sim-gpios" */
	if (IS_ERR(desc)) {
		ret = PTR_ERR(desc);
		pr_err("gpiosim_irq: no line %u on chip %s (%d)\n", line, label, ret);
		goto err_pdev;
	}
	irq = gpiod_to_irq(desc);	/* maps the line in the chip's IRQ domain */
	if (irq < 0) {
		ret = irq;
		goto err_gpio;
	}
	ret = request_threaded_irq(irq, sim_hardirq, sim_thread,
				   IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING |
				   IRQF_ONESHOT, "gpiosim-svc", pdev);
	if (ret)
		goto err_gpio;
	d = irq_get_irq_data(irq);
	pr_info("gpiosim_irq: %s line %u -> Linux irq %d, hwirq %lu, domain %s\n",
		label, line, irq, d->hwirq, d->domain->name);
	return 0;

err_gpio:
	gpiod_put(desc);
err_pdev:
	platform_device_unregister(pdev);
err_table:
	gpiod_remove_lookup_table(&svc_lookup);
	return ret;
}

static void __exit gpiosim_irq_exit(void)
{
	free_irq(irq, pdev);	/* waits for running handlers, stops the thread */
	gpiod_put(desc);
	platform_device_unregister(pdev);
	gpiod_remove_lookup_table(&svc_lookup);
	pr_info("gpiosim_irq: %u hard, %u threaded invocations\n",
		hard_count, thread_count);
}

module_init(gpiosim_irq_init);
module_exit(gpiosim_irq_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Threaded IRQ on a gpio-sim line");
