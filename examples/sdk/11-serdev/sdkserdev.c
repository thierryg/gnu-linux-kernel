// SPDX-License-Identifier: GPL-2.0
/*
 * sdkserdev.c - SDK template: a serdev client driver, i.e. a driver for a
 * device that sits on a UART (GPS, Bluetooth HCI, modem, sensor...) and that
 * the kernel drives itself, instead of leaving a /dev/ttyX to user space.
 *
 * serdev (drivers/tty/serdev/) turns a UART port whose firmware node has a
 * child node into a "serial" bus controller (serialN) with one device
 * (serialN-0); the port then has NO /dev/tty node. The client driver opens
 * the port, sets the line, writes with serdev_device_write() and receives
 * bytes through its receive_buf() callback.
 *
 * The device here is a (fictional) sensor with a line protocol at 115200 8N1:
 *   "ID?\n" -> "SDKSENSOR <version>\n"     "T?\n" -> "T=<degrees>\n"
 * Writing a command to the sysfs file "query" sends it and waits (1 s) for
 * the reply line, which reading "query" returns. In the lab the sensor is a
 * user-space program (user/serdev_sim.c) at the other end of the 10-uart
 * null-modem cable, and the serdev node is created by sdkserdev_dt.c.
 *
 * Device tree:
 *	&uart1 {
 *		sensor {
 *			compatible = "example,sdkserdev";
 *			current-speed = <115200>;
 *		};
 *	};
 */
#include <linux/completion.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/property.h>
#include <linux/serdev.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#define SDKSERDEV_LINE		64
#define SDKSERDEV_TIMEOUT	msecs_to_jiffies(1000)

struct sdkserdev {
	struct serdev_device *serdev;
	struct mutex xfer_lock;		/* one query at a time */
	spinlock_t rx_lock;		/* rx_buf/rx_len/reply against receive_buf */
	char rx_buf[SDKSERDEV_LINE];
	size_t rx_len;
	char reply[SDKSERDEV_LINE];	/* [rx_lock] last complete line */
	struct completion line_done;
	unsigned long lines, overruns;
};

/*
 * receive_buf(): called by the TTY layer (flush_to_ldisc work, process
 * context) with the bytes received. Return how many were consumed: what is
 * not consumed stays in the TTY buffer and is offered again later.
 */
static size_t sdkserdev_receive_buf(struct serdev_device *serdev,
				    const u8 *data, size_t count)
{
	struct sdkserdev *s = serdev_device_get_drvdata(serdev);
	bool done = false;
	size_t i;

	spin_lock(&s->rx_lock);
	for (i = 0; i < count; i++) {
		char c = data[i];

		if (c == '\r')
			continue;
		if (c == '\n') {
			s->rx_buf[s->rx_len] = '\0';
			strscpy(s->reply, s->rx_buf, sizeof(s->reply));
			s->rx_len = 0;
			s->lines++;
			done = true;
		} else if (s->rx_len < SDKSERDEV_LINE - 1) {
			s->rx_buf[s->rx_len++] = c;
		} else {
			s->overruns++;	/* line too long: drop the byte */
		}
	}
	spin_unlock(&s->rx_lock);
	if (done)
		complete(&s->line_done);
	return count;
}

static const struct serdev_device_ops sdkserdev_ops = {
	.receive_buf = sdkserdev_receive_buf,
	.write_wakeup = serdev_device_write_wakeup,	/* wakes serdev_device_write() */
};

/* Send "cmd\n" and wait for one reply line. Process context. */
static int sdkserdev_query(struct sdkserdev *s, const char *cmd, size_t len)
{
	int ret;

	mutex_lock(&s->xfer_lock);
	reinit_completion(&s->line_done);
	ret = serdev_device_write(s->serdev, cmd, len, SDKSERDEV_TIMEOUT);
	if (ret >= 0 && ret != len)
		ret = -EIO;
	if (ret >= 0 && serdev_device_write(s->serdev, "\n", 1, SDKSERDEV_TIMEOUT) != 1)
		ret = -EIO;
	if (ret >= 0 && !wait_for_completion_timeout(&s->line_done, SDKSERDEV_TIMEOUT))
		ret = -ETIMEDOUT;
	mutex_unlock(&s->xfer_lock);
	return ret < 0 ? ret : 0;
}

static ssize_t query_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct sdkserdev *s = dev_get_drvdata(dev);
	size_t len = strcspn(buf, "\n");
	int ret;

	if (!len || len >= SDKSERDEV_LINE)
		return -EINVAL;
	ret = sdkserdev_query(s, buf, len);
	return ret ? ret : count;
}

static ssize_t query_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdkserdev *s = dev_get_drvdata(dev);
	ssize_t n;

	spin_lock(&s->rx_lock);
	n = sysfs_emit(buf, "%s\n", s->reply);
	spin_unlock(&s->rx_lock);
	return n;
}
static DEVICE_ATTR_RW(query);

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct sdkserdev *s = dev_get_drvdata(dev);

	return sysfs_emit(buf, "lines %lu overruns %lu\n", READ_ONCE(s->lines),
			  READ_ONCE(s->overruns));
}
static DEVICE_ATTR_RO(stats);

static struct attribute *sdkserdev_attrs[] = {
	&dev_attr_query.attr,
	&dev_attr_stats.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkserdev);

static int sdkserdev_probe(struct serdev_device *serdev)
{
	struct device *dev = &serdev->dev;
	struct sdkserdev *s;
	u32 speed = 115200;
	unsigned int real;
	int ret;

	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	s->serdev = serdev;
	mutex_init(&s->xfer_lock);
	spin_lock_init(&s->rx_lock);
	init_completion(&s->line_done);
	serdev_device_set_drvdata(serdev, s);
	/* Set the callbacks BEFORE opening: bytes may arrive at once. */
	serdev_device_set_client_ops(serdev, &sdkserdev_ops);

	/* Opens the underlying tty port (uart startup()); closed by devm. */
	ret = devm_serdev_device_open(dev, serdev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot open the port\n");
	device_property_read_u32(dev, "current-speed", &speed);
	real = serdev_device_set_baudrate(serdev, speed);
	serdev_device_set_flow_control(serdev, false);
	ret = serdev_device_set_parity(serdev, SERDEV_PARITY_NONE);
	if (ret)
		return ret;
	dev_info(dev, "sensor on %s, %u baud\n", dev_name(dev->parent), real);
	return 0;
}

static const struct of_device_id sdkserdev_of_match[] = {
	{ .compatible = "example,sdkserdev" },
	{ }
};
MODULE_DEVICE_TABLE(of, sdkserdev_of_match);

static struct serdev_device_driver sdkserdev_driver = {
	.probe = sdkserdev_probe,
	.driver = {
		.name = "sdkserdev",
		.of_match_table = sdkserdev_of_match,
		.dev_groups = sdkserdev_groups,
	},
};
module_serdev_device_driver(sdkserdev_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: serdev client driver for a line-protocol sensor");
MODULE_LICENSE("GPL");
