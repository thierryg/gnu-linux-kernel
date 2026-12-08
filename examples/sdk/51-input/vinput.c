// SPDX-License-Identifier: GPL-2.0
/*
 * vinput.c - SDK template: input device drivers (input_dev).
 *
 * One platform device, two input devices, the two classic input driver
 * shapes:
 *
 *   "vinput keypad"    interrupt-driven: 8 keys reported by scancode,
 *                      remappable keymap (EVIOCSKEYCODE), MSC_SCAN,
 *                      autorepeat (EV_REP), a Caps Lock LED (EV_LED)
 *                      handled by the ->event() callback, open/close
 *                      driving runtime PM;
 *   "vinput joystick"  polled: two axes and a trigger button read every
 *                      poll interval by the input core's poller
 *                      (input_setup_polling()), fuzz and flat filtering.
 *
 * The "hardware" is in memory and driven from debugfs:
 *   echo 'SCAN 1|0' > /sys/kernel/debug/vinput/key    press/release
 *   echo 'X Y BTN'  > /sys/kernel/debug/vinput/joy    stick position
 * The key file plays the role of the keypad controller's interrupt.
 *
 * To turn it into a real driver: read the scancode from the controller in
 * a (threaded) interrupt handler, read the ADC/I2C stick in the poll
 * callback, take the keymap from firmware (linux,keymap property with
 * matrix_keypad_build_keymap() or sparse_keymap_setup()).
 */
#include <linux/debugfs.h>
#include <linux/input.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>

#define VINPUT_NKEYS	8
#define VINPUT_AXIS_MAX	1023

/* Default scancode -> keycode table, copied per device (remappable). */
static const unsigned short vinput_default_keymap[VINPUT_NKEYS] = {
	KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
	KEY_ENTER, KEY_ESC, KEY_A, KEY_B,
};

struct vinput {
	struct device *dev;
	struct input_dev *keypad;
	struct input_dev *joystick;
	unsigned short keymap[VINPUT_NKEYS];
	/*
	 * Protects the simulated hardware state below. The joystick poll runs
	 * from a workqueue, debugfs writes from process context and ->event()
	 * with the input core's event_lock held and interrupts off: spinlock
	 * with irqsave everywhere.
	 */
	spinlock_t lock;
	bool keypad_on;			/* "powered" (keypad opened)  */
	int joy_x, joy_y, joy_btn;	/* stick registers            */
	unsigned long leds;		/* LED state set by user space */
	unsigned int key_events;
	struct dentry *dbg;
};

/* ------------------------------------------------------------------ */
/* keypad: open/close/event callbacks                                  */
/* ------------------------------------------------------------------ */

/*
 * First user opened an event node (or the device was uninhibited): power
 * the controller up and enable its interrupt. Sleeping is allowed here.
 */
static int vinput_keypad_open(struct input_dev *input)
{
	struct vinput *vi = input_get_drvdata(input);
	unsigned long flags;
	int ret;

	ret = pm_runtime_resume_and_get(vi->dev);
	if (ret)
		return ret;
	spin_lock_irqsave(&vi->lock, flags);
	vi->keypad_on = true;
	spin_unlock_irqrestore(&vi->lock, flags);
	dev_dbg(vi->dev, "keypad opened\n");
	return 0;
}

/* Last user closed (or device inhibited): stop events, allow power-off. */
static void vinput_keypad_close(struct input_dev *input)
{
	struct vinput *vi = input_get_drvdata(input);
	unsigned long flags;

	spin_lock_irqsave(&vi->lock, flags);
	vi->keypad_on = false;
	spin_unlock_irqrestore(&vi->lock, flags);
	pm_runtime_put(vi->dev);
	dev_dbg(vi->dev, "keypad closed\n");
}

/*
 * Events sent TO the device (write() on the event node, or the console
 * keyboard handler toggling Caps Lock): EV_LED here. Called with
 * dev->event_lock held and interrupts disabled: no sleeping. A driver on
 * a slow bus stores the request and schedules a work item.
 */
static int vinput_keypad_event(struct input_dev *input, unsigned int type,
			       unsigned int code, int value)
{
	struct vinput *vi = input_get_drvdata(input);

	/*
	 * EV_REP: the core reprograms the repeat rate on uninhibit/resume.
	 * Autorepeat is done in software by the core here (EV_REP set, no
	 * hardware repeat), so there is nothing to program.
	 */
	if (type == EV_REP)
		return 0;
	if (type != EV_LED || code > LED_MAX)
		return -EINVAL;

	spin_lock(&vi->lock);
	__assign_bit(code, &vi->leds, value);
	spin_unlock(&vi->lock);
	dev_info(vi->dev, "LED %u -> %d\n", code, value);
	return 0;
}

/*
 * The keypad "interrupt": one scancode changed state. Report the raw
 * scancode (MSC_SCAN, used by udev hwdb keymaps) then the mapped key,
 * then close the packet with EV_SYN/SYN_REPORT.
 */
static int vinput_keypad_irq(struct vinput *vi, unsigned int scan, int value)
{
	unsigned long flags;
	bool on;

	spin_lock_irqsave(&vi->lock, flags);
	on = vi->keypad_on;
	if (on)
		vi->key_events++;
	spin_unlock_irqrestore(&vi->lock, flags);
	if (!on)
		return -EAGAIN;		/* controller powered off */

	input_event(vi->keypad, EV_MSC, MSC_SCAN, scan);
	input_report_key(vi->keypad, vi->keymap[scan], value);
	input_sync(vi->keypad);
	return 0;
}

/* ------------------------------------------------------------------ */
/* joystick: poll callback (input core's poller, workqueue context)    */
/* ------------------------------------------------------------------ */

static void vinput_joystick_poll(struct input_dev *input)
{
	struct vinput *vi = input_get_drvdata(input);
	unsigned long flags;
	int x, y, btn;

	spin_lock_irqsave(&vi->lock, flags);
	x = vi->joy_x;
	y = vi->joy_y;
	btn = vi->joy_btn;
	spin_unlock_irqrestore(&vi->lock, flags);

	/* The core drops values equal to the last one (or within fuzz). */
	input_report_abs(input, ABS_X, x);
	input_report_abs(input, ABS_Y, y);
	input_report_key(input, BTN_TRIGGER, btn);
	input_sync(input);
}

/* ------------------------------------------------------------------ */
/* debugfs: the test bench                                             */
/* ------------------------------------------------------------------ */

static int vinput_parse(const char __user *ubuf, size_t len, char *buf,
			size_t size)
{
	if (len >= size)
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	return 0;
}

static ssize_t vinput_key_write(struct file *file, const char __user *ubuf,
				size_t len, loff_t *ppos)
{
	struct vinput *vi = file->private_data;
	unsigned int scan, value;
	char buf[16];
	int ret;

	ret = vinput_parse(ubuf, len, buf, sizeof(buf));
	if (ret)
		return ret;
	if (sscanf(buf, "%u %u", &scan, &value) != 2 ||
	    scan >= VINPUT_NKEYS || value > 2)	/* 2 = autorepeat */
		return -EINVAL;
	ret = vinput_keypad_irq(vi, scan, value);
	return ret ?: len;
}

static const struct file_operations vinput_key_fops = {
	.owner	= THIS_MODULE,
	.open	= simple_open,
	.write	= vinput_key_write,
};

static ssize_t vinput_joy_write(struct file *file, const char __user *ubuf,
				size_t len, loff_t *ppos)
{
	struct vinput *vi = file->private_data;
	unsigned long flags;
	int x, y, btn, ret;
	char buf[32];

	ret = vinput_parse(ubuf, len, buf, sizeof(buf));
	if (ret)
		return ret;
	if (sscanf(buf, "%d %d %d", &x, &y, &btn) != 3)
		return -EINVAL;
	spin_lock_irqsave(&vi->lock, flags);
	vi->joy_x = clamp(x, 0, VINPUT_AXIS_MAX);
	vi->joy_y = clamp(y, 0, VINPUT_AXIS_MAX);
	vi->joy_btn = !!btn;
	spin_unlock_irqrestore(&vi->lock, flags);
	return len;
}

static const struct file_operations vinput_joy_fops = {
	.owner	= THIS_MODULE,
	.open	= simple_open,
	.write	= vinput_joy_write,
};

static int vinput_state_show(struct seq_file *s, void *unused)
{
	struct vinput *vi = s->private;
	unsigned long flags;

	spin_lock_irqsave(&vi->lock, flags);
	seq_printf(s, "keypad_on %d\nkey_events %u\nleds %#lx\n",
		   vi->keypad_on, vi->key_events, vi->leds);
	seq_printf(s, "joy %d %d %d\n", vi->joy_x, vi->joy_y, vi->joy_btn);
	spin_unlock_irqrestore(&vi->lock, flags);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(vinput_state);

static void vinput_debugfs_remove(void *data)
{
	debugfs_remove_recursive(data);
}

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

static int vinput_setup_keypad(struct vinput *vi)
{
	struct input_dev *input;
	unsigned int i;

	/* devm_: unregistered and freed automatically on unbind. */
	input = devm_input_allocate_device(vi->dev);
	if (!input)
		return -ENOMEM;

	input->name = "vinput keypad";
	input->phys = "vinput/input0";	/* stable path, used by udev */
	input->id.bustype = BUS_HOST;
	input->id.vendor = 0x0001;
	input->id.product = 0x0001;
	input->id.version = 0x0100;
	input->open = vinput_keypad_open;
	input->close = vinput_keypad_close;
	input->event = vinput_keypad_event;

	/* The keymap: lets EVIOCGKEYCODE/EVIOCSKEYCODE remap scancodes. */
	memcpy(vi->keymap, vinput_default_keymap, sizeof(vi->keymap));
	input->keycode = vi->keymap;
	input->keycodesize = sizeof(vi->keymap[0]);
	input->keycodemax = ARRAY_SIZE(vi->keymap);

	/* Capabilities: what EVIOCGBIT reports and what the core accepts. */
	__set_bit(EV_REP, input->evbit);	/* software autorepeat */
	input_set_capability(input, EV_MSC, MSC_SCAN);
	input_set_capability(input, EV_LED, LED_CAPSL);
	for (i = 0; i < VINPUT_NKEYS; i++)
		input_set_capability(input, EV_KEY, vi->keymap[i]);
	__clear_bit(KEY_RESERVED, input->keybit);

	input_set_drvdata(input, vi);
	vi->keypad = input;
	return input_register_device(input);
}

static int vinput_setup_joystick(struct vinput *vi)
{
	struct input_dev *input;
	int ret;

	input = devm_input_allocate_device(vi->dev);
	if (!input)
		return -ENOMEM;

	input->name = "vinput joystick";
	input->phys = "vinput/input1";
	input->id.bustype = BUS_HOST;
	input->id.vendor = 0x0001;
	input->id.product = 0x0002;
	input->id.version = 0x0100;

	/* min, max, fuzz (noise filter), flat (dead zone) */
	input_set_abs_params(input, ABS_X, 0, VINPUT_AXIS_MAX, 4, 8);
	input_set_abs_params(input, ABS_Y, 0, VINPUT_AXIS_MAX, 4, 8);
	input_set_capability(input, EV_KEY, BTN_TRIGGER);

	/*
	 * Polled device: the core runs vinput_joystick_poll() from a delayed
	 * work only while the device is open; the interval is tunable in
	 * /sys/class/input/inputN/poll (bounded by min/max).
	 */
	ret = input_setup_polling(input, vinput_joystick_poll);
	if (ret)
		return ret;
	input_set_poll_interval(input, 20);
	input_set_min_poll_interval(input, 10);
	input_set_max_poll_interval(input, 1000);

	input_set_drvdata(input, vi);
	vi->joystick = input;
	return input_register_device(input);
}

static int vinput_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vinput *vi;
	int ret;

	vi = devm_kzalloc(dev, sizeof(*vi), GFP_KERNEL);
	if (!vi)
		return -ENOMEM;
	vi->dev = dev;
	spin_lock_init(&vi->lock);
	vi->joy_x = vi->joy_y = VINPUT_AXIS_MAX / 2;	/* centered */
	platform_set_drvdata(pdev, vi);

	/* Runtime PM before registration: open() may come immediately. */
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	ret = vinput_setup_keypad(vi);
	if (ret)
		return dev_err_probe(dev, ret, "keypad registration failed\n");
	ret = vinput_setup_joystick(vi);
	if (ret)
		return dev_err_probe(dev, ret, "joystick registration failed\n");

	vi->dbg = debugfs_create_dir("vinput", NULL);
	debugfs_create_file("key", 0200, vi->dbg, vi, &vinput_key_fops);
	debugfs_create_file("joy", 0200, vi->dbg, vi, &vinput_joy_fops);
	debugfs_create_file("state", 0400, vi->dbg, vi, &vinput_state_fops);
	ret = devm_add_action_or_reset(dev, vinput_debugfs_remove, vi->dbg);
	if (ret)
		return ret;

	dev_info(dev, "keypad %s, joystick %s\n", dev_name(&vi->keypad->dev),
		 dev_name(&vi->joystick->dev));
	return 0;
}

/* Runtime PM callbacks: a real keypad gates its clock here. */
static int vinput_runtime_suspend(struct device *dev)
{
	dev_dbg(dev, "runtime suspend\n");
	return 0;
}

static int vinput_runtime_resume(struct device *dev)
{
	dev_dbg(dev, "runtime resume\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(vinput_pm_ops, vinput_runtime_suspend,
				 vinput_runtime_resume, NULL);

static const struct of_device_id vinput_of_match[] = {
	{ .compatible = "example,vinput" },
	{ }
};
MODULE_DEVICE_TABLE(of, vinput_of_match);

static const struct platform_device_id vinput_ids[] = {
	{ .name = "vinput" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vinput_ids);

static struct platform_driver vinput_driver = {
	.probe		= vinput_probe,
	.id_table	= vinput_ids,
	.driver		= {
		.name		= "vinput",
		.of_match_table	= vinput_of_match,
		.pm		= pm_ptr(&vinput_pm_ops),
	},
};

/*
 * Lab only: create the platform device that firmware (DT/ACPI) would
 * describe on a real board. Delete this and use
 * module_platform_driver(vinput_driver) in a real driver.
 */
static struct platform_device *vinput_pdev;

static int __init vinput_init(void)
{
	int ret;

	ret = platform_driver_register(&vinput_driver);
	if (ret)
		return ret;
	vinput_pdev = platform_device_register_simple("vinput",
						      PLATFORM_DEVID_NONE,
						      NULL, 0);
	if (IS_ERR(vinput_pdev)) {
		platform_driver_unregister(&vinput_driver);
		return PTR_ERR(vinput_pdev);
	}
	return 0;
}

static void __exit vinput_exit(void)
{
	platform_device_unregister(vinput_pdev);
	platform_driver_unregister(&vinput_driver);
}

module_init(vinput_init);
module_exit(vinput_exit);

MODULE_DESCRIPTION("SDK template: interrupt-driven keypad and polled joystick");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
