// SPDX-License-Identifier: GPL-2.0
/*
 * sdkhid - template of a HID device driver (struct hid_driver).
 *
 * The device: an "SDK macro pad" (1209:0005, a pid.codes test ID) with four
 * buttons, a dial, four LEDs (output report), a mode byte (feature report)
 * and a vendor-defined "sensor" input report. Its report descriptor is in
 * user/sdkhid_desc.h; it reaches this driver over any HID transport:
 *   - USB (usbhid): a configfs f_hid gadget on dummy_hcd in the lab,
 *   - uhid: a user-space program (user/sdkhid_uhid.c) creates the device,
 *   - also I2C-HID, Bluetooth (hidp/uhid), BPF... the driver does not care.
 *
 * A HID driver does not touch the transport: the HID core parses the report
 * descriptor, the transport ("low-level") driver moves reports, and the
 * driver hooks in where the generic handling (hid-generic + hid-input) is not
 * enough:
 *   report_fixup      fix a broken report descriptor before it is parsed
 *   input_mapping     choose the input event code of a usage (or ignore it)
 *   input_configured  the input_dev exists: last chance to tune it
 *   raw_event         see every report as bytes (vendor data, quirks)
 *   event             see every usage value (here: invert the dial)
 *   suspend/resume/reset_resume   power management of the device state
 * and it talks to the device with hid_hw_raw_request() (GET/SET_REPORT on
 * feature/output reports) and hid_hw_output_report().
 */
#include <linux/hid.h>
#include <linux/input.h>
#include <linux/module.h>
#include <linux/spinlock.h>
#include <linux/sysfs.h>
#include <linux/unaligned.h>

#define SDKHID_VID		0x1209
#define SDKHID_PID		0x0005

#define SDKHID_RID_BUTTONS	1	/* input: 4 buttons + dial */
#define SDKHID_RID_LEDS		2	/* output: LED bitmap */
#define SDKHID_RID_MODE		3	/* feature: mode byte */
#define SDKHID_RID_SENSOR	4	/* input: 2 x u16, vendor usages */

static bool invert_dial;
module_param(invert_dial, bool, 0644);
MODULE_PARM_DESC(invert_dial, "report the dial in the opposite direction");

struct sdkhid {
	struct hid_device	*hdev;
	/* lock protects the fields below: raw_event() runs in atomic
	 * context (USB: URB completion), sysfs in process context */
	spinlock_t		lock;
	u16			sensor[2];
	unsigned int		reports;
	u8			leds;
	u8			mode;		/* last mode written (for reset_resume) */
};

/*
 * report_fixup(): called by hid_open_report() with a copy of the descriptor
 * as read from the device, before parsing. Return the buffer to use (the same
 * one modified in place, or a static fixed array) and its size in *rsize.
 * Real-life example: our device declares the dial "Logical Minimum (0)"
 * although it sends signed values; with a minimum of 0 the HID core would
 * treat -1 (0xff) as 255, out of range, and drop it. Typical quirk code: check
 * the size and the exact bytes before patching, never patch blindly.
 */
static const __u8 *sdkhid_report_fixup(struct hid_device *hdev, __u8 *rdesc,
				       unsigned int *rsize)
{
	/* Usage (Dial) 0x09 0x37 at offset 30, Logical Minimum (0) 0x15 0x00 */
	if (*rsize == 78 && rdesc[30] == 0x09 && rdesc[31] == 0x37 &&
	    rdesc[32] == 0x15 && rdesc[33] == 0x00) {
		hid_info(hdev, "fixing up dial logical minimum (0 -> -127)\n");
		rdesc[33] = 0x81;
	}
	return rdesc;
}

/*
 * input_mapping(): called by hid-input for every usage of every report while
 * building the input device. Return 0: default mapping, 1: mapped here
 * (hid_map_usage*() filled usage->type/code), -1: ignore this usage.
 */
static int sdkhid_input_mapping(struct hid_device *hdev, struct hid_input *hi,
				struct hid_field *field, struct hid_usage *usage,
				unsigned long **bit, int *max)
{
	static const u16 keys[] = { KEY_PLAYPAUSE, KEY_NEXTSONG,
				    KEY_PREVIOUSSONG, KEY_MUTE };
	unsigned int n = usage->hid & HID_USAGE;

	if ((usage->hid & HID_USAGE_PAGE) == HID_UP_BUTTON) {
		if (n < 1 || n > ARRAY_SIZE(keys))
			return -1;
		hid_map_usage_clear(hi, usage, bit, max, EV_KEY, keys[n - 1]);
		return 1;
	}
	/* Vendor page: no input event, raw_event() handles the sensor. */
	if ((usage->hid & HID_USAGE_PAGE) == HID_UP_MSVENDOR)
		return -1;
	return 0;	/* the dial: default mapping to REL_DIAL */
}

/*
 * input_configured(): the input_dev is set up but not yet registered.
 * Here: a nicer name than "<vendor> <product>".
 */
static int sdkhid_input_configured(struct hid_device *hdev, struct hid_input *hi)
{
	hi->input->name = devm_kasprintf(&hdev->dev, GFP_KERNEL, "%s Keys",
					 hdev->name);
	return hi->input->name ? 0 : -ENOMEM;
}

/*
 * raw_event(): every input report, as received, before the HID core parses
 * it. Atomic context. data[0] is the report ID (numbered reports). Return 0
 * to let the core continue, 1 to stop processing, < 0 on error.
 */
static int sdkhid_raw_event(struct hid_device *hdev, struct hid_report *report,
			    u8 *data, int size)
{
	struct sdkhid *sh = hid_get_drvdata(hdev);
	unsigned long flags;

	spin_lock_irqsave(&sh->lock, flags);
	sh->reports++;
	if (report->id == SDKHID_RID_SENSOR && size >= 5) {
		sh->sensor[0] = get_unaligned_le16(data + 1);
		sh->sensor[1] = get_unaligned_le16(data + 3);
	}
	spin_unlock_irqrestore(&sh->lock, flags);
	return 0;
}

/*
 * event(): one call per usage value, after parsing; only for the usages in
 * sdkhid_usages[]. Return 0 for the default handling, 1 if handled here.
 */
static int sdkhid_event(struct hid_device *hdev, struct hid_field *field,
			struct hid_usage *usage, __s32 value)
{
	if (!invert_dial || !(hdev->claimed & HID_CLAIMED_INPUT) || !field->hidinput)
		return 0;
	input_event(field->hidinput->input, usage->type, usage->code, -value);
	return 1;
}

static const struct hid_usage_id sdkhid_usages[] = {
	{ HID_GD_DIAL, EV_REL, REL_DIAL },
	{ HID_TERMINATOR, HID_TERMINATOR, HID_TERMINATOR }
};

/* Feature report helpers: buffer must be kmalloc()ed (it may be DMAed). */
static int sdkhid_set_mode(struct sdkhid *sh, u8 mode)
{
	u8 *buf = kmalloc(2, GFP_KERNEL);
	int ret;

	if (!buf)
		return -ENOMEM;
	buf[0] = SDKHID_RID_MODE;
	buf[1] = mode;
	ret = hid_hw_raw_request(sh->hdev, SDKHID_RID_MODE, buf, 2,
				 HID_FEATURE_REPORT, HID_REQ_SET_REPORT);
	kfree(buf);
	return ret < 0 ? ret : 0;
}

static int sdkhid_get_mode(struct sdkhid *sh)
{
	u8 *buf = kzalloc(2, GFP_KERNEL);
	int ret;

	if (!buf)
		return -ENOMEM;
	ret = hid_hw_raw_request(sh->hdev, SDKHID_RID_MODE, buf, 2,
				 HID_FEATURE_REPORT, HID_REQ_GET_REPORT);
	if (ret >= 2)
		ret = buf[1];
	else if (ret >= 0)
		ret = -EIO;
	kfree(buf);
	return ret;
}

/*
 * Output report: the interrupt OUT endpoint if the transport has one
 * (hid_hw_output_report), otherwise a SET_REPORT control request.
 */
static int sdkhid_set_leds(struct sdkhid *sh, u8 leds)
{
	u8 *buf = kmalloc(2, GFP_KERNEL);
	int ret;

	if (!buf)
		return -ENOMEM;
	buf[0] = SDKHID_RID_LEDS;
	buf[1] = leds;
	ret = hid_hw_output_report(sh->hdev, buf, 2);
	if (ret == -ENOSYS)
		ret = hid_hw_raw_request(sh->hdev, SDKHID_RID_LEDS, buf, 2,
					 HID_OUTPUT_REPORT, HID_REQ_SET_REPORT);
	kfree(buf);
	return ret < 0 ? ret : 0;
}

/* sysfs, in /sys/bus/hid/devices/0003:1209:0005.NNNN/ */
static ssize_t sensor_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	struct sdkhid *sh = hid_get_drvdata(to_hid_device(dev));
	u16 s0, s1;
	unsigned int n;

	spin_lock_irq(&sh->lock);
	s0 = sh->sensor[0];
	s1 = sh->sensor[1];
	n = sh->reports;
	spin_unlock_irq(&sh->lock);
	return sysfs_emit(buf, "%u %u (reports: %u)\n", s0, s1, n);
}
static DEVICE_ATTR_RO(sensor);

static ssize_t leds_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct sdkhid *sh = hid_get_drvdata(to_hid_device(dev));

	return sysfs_emit(buf, "0x%02x\n", READ_ONCE(sh->leds));
}

static ssize_t leds_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct sdkhid *sh = hid_get_drvdata(to_hid_device(dev));
	u8 v;
	int ret;

	ret = kstrtou8(buf, 0, &v);
	if (ret)
		return ret;
	ret = sdkhid_set_leds(sh, v & 0x0f);
	if (ret)
		return ret;
	WRITE_ONCE(sh->leds, v & 0x0f);
	return count;
}
static DEVICE_ATTR_RW(leds);

static ssize_t mode_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	int ret = sdkhid_get_mode(hid_get_drvdata(to_hid_device(dev)));

	return ret < 0 ? ret : sysfs_emit(buf, "%d\n", ret);
}

static ssize_t mode_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct sdkhid *sh = hid_get_drvdata(to_hid_device(dev));
	u8 v;
	int ret;

	ret = kstrtou8(buf, 0, &v);
	if (ret)
		return ret;
	ret = sdkhid_set_mode(sh, v);
	if (ret)
		return ret;
	WRITE_ONCE(sh->mode, v);
	return count;
}
static DEVICE_ATTR_RW(mode);

static struct attribute *sdkhid_attrs[] = {
	&dev_attr_sensor.attr,
	&dev_attr_leds.attr,
	&dev_attr_mode.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkhid);

/*
 * probe(): the HID core found a device matching sdkhid_ids[]. The usual
 * sequence is fixed: allocate, hid_parse() (reads + fixes up + parses the
 * descriptor), hid_hw_start() (connects hid-input, hidraw, hiddev and
 * starts the transport), then optional hid_hw_open() to receive reports
 * even when no user opened the input/hidraw nodes.
 */
static int sdkhid_probe(struct hid_device *hdev, const struct hid_device_id *id)
{
	struct sdkhid *sh;
	int ret;

	sh = devm_kzalloc(&hdev->dev, sizeof(*sh), GFP_KERNEL);
	if (!sh)
		return -ENOMEM;
	sh->hdev = hdev;
	spin_lock_init(&sh->lock);
	hid_set_drvdata(hdev, sh);

	ret = hid_parse(hdev);
	if (ret) {
		hid_err(hdev, "parse failed: %d\n", ret);
		return ret;
	}
	/* Sanity check of the parsed descriptor: is our sensor report there? */
	if (!hid_validate_values(hdev, HID_INPUT_REPORT, SDKHID_RID_SENSOR, 0, 2)) {
		hid_err(hdev, "sensor report missing\n");
		return -ENODEV;
	}
	ret = hid_hw_start(hdev, HID_CONNECT_DEFAULT);
	if (ret) {
		hid_err(hdev, "hw start failed: %d\n", ret);
		return ret;
	}
	/* Keep the interrupt IN pipe running: raw_event() sees every report. */
	ret = hid_hw_open(hdev);
	if (ret) {
		hid_err(hdev, "hw open failed: %d\n", ret);
		goto err_stop;
	}
	hid_info(hdev, "SDK macro pad on %s transport, %s\n",
		 hid_is_usb(hdev) ? "usb" : "non-usb",
		 hdev->claimed & HID_CLAIMED_INPUT ? "input connected" : "no input");
	return 0;

err_stop:
	hid_hw_stop(hdev);
	return ret;
}

/* remove(): reverse of probe; devm frees sh afterwards. */
static void sdkhid_remove(struct hid_device *hdev)
{
	hid_hw_close(hdev);
	hid_hw_stop(hdev);
}

/* suspend(): the transport stops the IN pipe itself; nothing to save here. */
static int sdkhid_suspend(struct hid_device *hdev, pm_message_t message)
{
	return 0;
}

/* resume(): the device kept its state. */
static int sdkhid_resume(struct hid_device *hdev)
{
	return 0;
}

/*
 * reset_resume(): the device was reset/lost power: restore what the driver
 * set (mode and LEDs). Only USB transports call it.
 */
static int sdkhid_reset_resume(struct hid_device *hdev)
{
	struct sdkhid *sh = hid_get_drvdata(hdev);
	int ret;

	ret = sdkhid_set_mode(sh, READ_ONCE(sh->mode));
	if (!ret)
		ret = sdkhid_set_leds(sh, READ_ONCE(sh->leds));
	return ret;
}

/*
 * HID_USB_DEVICE() = HID_DEVICE(BUS_USB, HID_GROUP_ANY, vid, pid): the bus is
 * the one the transport reports (uhid lets user space say BUS_USB).
 * MODULE_DEVICE_TABLE(hid, ...) makes "hid:b0003g*v00001209p00000005"
 * aliases: udev loads the module; the HID core then unbinds hid-generic and
 * binds the most specific driver.
 */
static const struct hid_device_id sdkhid_ids[] = {
	{ HID_USB_DEVICE(SDKHID_VID, SDKHID_PID) },
	{ }
};
MODULE_DEVICE_TABLE(hid, sdkhid_ids);

static struct hid_driver sdkhid_driver = {
	.name			= "sdkhid",
	.id_table		= sdkhid_ids,
	.probe			= sdkhid_probe,
	.remove			= sdkhid_remove,
	.report_fixup		= sdkhid_report_fixup,
	.input_mapping		= sdkhid_input_mapping,
	.input_configured	= sdkhid_input_configured,
	.raw_event		= sdkhid_raw_event,
	.event			= sdkhid_event,
	.usage_table		= sdkhid_usages,
	.suspend		= pm_ptr(sdkhid_suspend),
	.resume			= pm_ptr(sdkhid_resume),
	.reset_resume		= pm_ptr(sdkhid_reset_resume),
	.driver.dev_groups	= sdkhid_groups,
};
module_hid_driver(sdkhid_driver);

MODULE_DESCRIPTION("SDK template: HID driver (fixup, mapping, raw_event, reports)");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
