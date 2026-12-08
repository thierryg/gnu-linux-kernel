// SPDX-License-Identifier: GPL-2.0
/*
 * viio.c - SDK template: an Industrial I/O (IIO) driver.
 *
 * Simulated device: a 3-axis accelerometer (16-bit, 1 mg/LSB) with an
 * on-chip temperature sensor. It shows:
 *   - channel specification (struct iio_chan_spec): modified channels,
 *     shared and separate info masks, scan_index/scan_type for buffers,
 *     the soft timestamp channel;
 *   - direct mode: in_accel_x_raw, in_accel_scale, in_temp_raw/offset/scale,
 *     sampling_frequency with an "available" list (->read_avail);
 *   - triggered buffer: devm_iio_triggered_buffer_setup(), a pollfunc that
 *     timestamps in hard IRQ context and a threaded handler that reads the
 *     active channels and pushes one scan with iio_push_to_buffers_with_ts();
 *     any trigger works (the hrtimer software trigger in the test);
 *   - direct/buffered mutual exclusion with iio_device_claim_direct();
 *   - runtime PM: powered while a raw read runs or the buffer is enabled.
 *
 * The sample generator is deterministic: sample n gives x = (7n mod 512)
 * - 256, y = -x, z = 1000 (1 g), temp raw 1500.
 *
 * To turn it into a real driver: make it an i2c/spi driver, read the
 * registers through regmap in viio_read_sample(), and register the chip's
 * data-ready interrupt as a device trigger (devm_iio_trigger_alloc() +
 * iio_trigger_poll() from the IRQ handler).
 */
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>

enum viio_scan {
	VIIO_ACCEL_X,
	VIIO_ACCEL_Y,
	VIIO_ACCEL_Z,
	VIIO_TEMP,
	VIIO_TIMESTAMP,
};

struct viio {
	struct device *dev;
	struct mutex lock;		/* protects sample counter and odr */
	u32 sample;			/* sample generator counter */
	int odr_hz;			/* output data rate */
	/* One scan: 4 x s16, padding, then an aligned s64 timestamp. */
	IIO_DECLARE_BUFFER_WITH_TS(s16, scan, 4);
};

static const int viio_odr_avail[] = { 10, 50, 100, 400 };

/* One accelerometer axis: raw value per axis, scale shared by the type. */
#define VIIO_ACCEL_CHAN(axis, idx) {					\
	.type = IIO_ACCEL,						\
	.modified = 1,							\
	.channel2 = IIO_MOD_##axis,					\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),			\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),		\
	.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ),	\
	.info_mask_shared_by_all_available =				\
		BIT(IIO_CHAN_INFO_SAMP_FREQ),				\
	.scan_index = idx,						\
	.scan_type = {							\
		.sign = 's',						\
		.realbits = 16,						\
		.storagebits = 16,					\
		.endianness = IIO_CPU,					\
	},								\
}

static const struct iio_chan_spec viio_channels[] = {
	VIIO_ACCEL_CHAN(X, VIIO_ACCEL_X),
	VIIO_ACCEL_CHAN(Y, VIIO_ACCEL_Y),
	VIIO_ACCEL_CHAN(Z, VIIO_ACCEL_Z),
	{
		/* processed = (raw + offset) * scale, in milli degree C */
		.type = IIO_TEMP,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) |
				      BIT(IIO_CHAN_INFO_OFFSET) |
				      BIT(IIO_CHAN_INFO_SCALE),
		.scan_index = VIIO_TEMP,
		.scan_type = {
			.sign = 's',
			.realbits = 12,		/* 12 significant bits */
			.storagebits = 16,
			.endianness = IIO_CPU,
		},
	},
	IIO_CHAN_SOFT_TIMESTAMP(VIIO_TIMESTAMP),
};

/* ------------------------------------------------------------------ */
/* "hardware" access                                                   */
/* ------------------------------------------------------------------ */

/* Read one conversion result. Called with vi->lock held. */
static s16 viio_read_sample(struct viio *vi, enum viio_scan ch, u32 n)
{
	s16 x = (s16)((n * 7) % 512) - 256;

	switch (ch) {
	case VIIO_ACCEL_X:
		return x;
	case VIIO_ACCEL_Y:
		return -x;
	case VIIO_ACCEL_Z:
		return 1000;
	default:
		return 1500;	/* temperature raw */
	}
}

/* ------------------------------------------------------------------ */
/* iio_info callbacks                                                  */
/* ------------------------------------------------------------------ */

/* Direct-mode raw read: resumes the chip, refused while buffering. */
static int viio_read_raw_direct(struct iio_dev *indio_dev,
				struct iio_chan_spec const *chan, int *val)
{
	struct viio *vi = iio_priv(indio_dev);
	int ret;

	if (!iio_device_claim_direct(indio_dev))
		return -EBUSY;		/* buffer enabled: data go there */

	ret = pm_runtime_resume_and_get(vi->dev);
	if (!ret) {
		mutex_lock(&vi->lock);
		*val = viio_read_sample(vi, chan->scan_index, vi->sample++);
		mutex_unlock(&vi->lock);
		pm_runtime_mark_last_busy(vi->dev);
		pm_runtime_put_autosuspend(vi->dev);
	}
	iio_device_release_direct(indio_dev);
	return ret ?: IIO_VAL_INT;
}

/*
 * Every "in_*" attribute read lands here; 'mask' says which info element
 * (raw, scale, offset, sampling_frequency). The return value tells the
 * core how to format val/val2.
 */
static int viio_read_raw(struct iio_dev *indio_dev,
			 struct iio_chan_spec const *chan,
			 int *val, int *val2, long mask)
{
	struct viio *vi = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		return viio_read_raw_direct(indio_dev, chan, val);
	case IIO_CHAN_INFO_SCALE:
		if (chan->type == IIO_ACCEL) {
			/* 1 mg/LSB = 0.009806650 m/s^2 */
			*val = 0;
			*val2 = 9806650;
			return IIO_VAL_INT_PLUS_NANO;
		}
		*val = 10;			/* 10 milli degree C per LSB */
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_OFFSET:
		*val = 1000;			/* (1500 + 1000) * 10 = 25 C */
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SAMP_FREQ:
		mutex_lock(&vi->lock);
		*val = vi->odr_hz;
		mutex_unlock(&vi->lock);
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

/* sampling_frequency_available: a list the core formats for us. */
static int viio_read_avail(struct iio_dev *indio_dev,
			   struct iio_chan_spec const *chan,
			   const int **vals, int *type, int *length, long mask)
{
	if (mask != IIO_CHAN_INFO_SAMP_FREQ)
		return -EINVAL;
	*vals = viio_odr_avail;
	*type = IIO_VAL_INT;
	*length = ARRAY_SIZE(viio_odr_avail);
	return IIO_AVAIL_LIST;
}

/* Writable info elements: only the output data rate here. */
static int viio_write_raw(struct iio_dev *indio_dev,
			  struct iio_chan_spec const *chan,
			  int val, int val2, long mask)
{
	struct viio *vi = iio_priv(indio_dev);
	unsigned int i;

	if (mask != IIO_CHAN_INFO_SAMP_FREQ)
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(viio_odr_avail); i++) {
		if (val == viio_odr_avail[i] && !val2) {
			/* Changing the ODR while streaming is refused. */
			if (!iio_device_claim_direct(indio_dev))
				return -EBUSY;
			mutex_lock(&vi->lock);
			vi->odr_hz = val;
			mutex_unlock(&vi->lock);
			iio_device_release_direct(indio_dev);
			return 0;
		}
	}
	return -EINVAL;
}

static const struct iio_info viio_info = {
	.read_raw	= viio_read_raw,
	.read_avail	= viio_read_avail,
	.write_raw	= viio_write_raw,
};

/* ------------------------------------------------------------------ */
/* triggered buffer                                                    */
/* ------------------------------------------------------------------ */

/*
 * Bottom half of the trigger (threaded IRQ): read every active channel,
 * pack them in scan order, append the timestamp taken by the top half
 * (iio_pollfunc_store_time) and push. Then tell the trigger we are done.
 */
static irqreturn_t viio_trigger_handler(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct viio *vi = iio_priv(indio_dev);
	unsigned int bit, i = 0;
	u32 n;

	mutex_lock(&vi->lock);
	n = vi->sample++;
	memset(vi->scan, 0, sizeof(vi->scan));
	iio_for_each_active_channel(indio_dev, bit)
		vi->scan[i++] = viio_read_sample(vi, bit, n);
	mutex_unlock(&vi->lock);

	iio_push_to_buffers_with_ts(indio_dev, vi->scan, sizeof(vi->scan),
				    pf->timestamp);
	iio_trigger_notify_done(indio_dev->trig);
	return IRQ_HANDLED;
}

/* Buffer about to be enabled: power the chip and start conversions. */
static int viio_buffer_preenable(struct iio_dev *indio_dev)
{
	struct viio *vi = iio_priv(indio_dev);

	dev_dbg(vi->dev, "buffer on, scan mask %*pb\n",
		iio_get_masklength(indio_dev), indio_dev->active_scan_mask);
	return pm_runtime_resume_and_get(vi->dev);
}

/* Buffer disabled: stop conversions, allow autosuspend. */
static int viio_buffer_postdisable(struct iio_dev *indio_dev)
{
	struct viio *vi = iio_priv(indio_dev);

	pm_runtime_mark_last_busy(vi->dev);
	pm_runtime_put_autosuspend(vi->dev);
	return 0;
}

static const struct iio_buffer_setup_ops viio_buffer_ops = {
	.preenable	= viio_buffer_preenable,
	.postdisable	= viio_buffer_postdisable,
};

/* ------------------------------------------------------------------ */
/* probe and PM                                                        */
/* ------------------------------------------------------------------ */

static int viio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct iio_dev *indio_dev;
	struct viio *vi;
	int ret;

	/* iio_dev and private data in one allocation. */
	indio_dev = devm_iio_device_alloc(dev, sizeof(*vi));
	if (!indio_dev)
		return -ENOMEM;
	vi = iio_priv(indio_dev);
	vi->dev = dev;
	vi->odr_hz = 100;
	ret = devm_mutex_init(dev, &vi->lock);
	if (ret)
		return ret;

	indio_dev->name = "viio-accel";	/* the "name" attribute */
	indio_dev->info = &viio_info;
	indio_dev->channels = viio_channels;
	indio_dev->num_channels = ARRAY_SIZE(viio_channels);
	indio_dev->modes = INDIO_DIRECT_MODE;	/* buffer setup adds its mode */

	/*
	 * Top half: iio_pollfunc_store_time records the timestamp in hard IRQ
	 * context; bottom half: viio_trigger_handler in a thread.
	 */
	ret = devm_iio_triggered_buffer_setup(dev, indio_dev,
					      iio_pollfunc_store_time,
					      viio_trigger_handler,
					      &viio_buffer_ops);
	if (ret)
		return dev_err_probe(dev, ret, "triggered buffer setup\n");

	pm_runtime_set_autosuspend_delay(dev, 200);
	pm_runtime_use_autosuspend(dev);
	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	/* Last: from here user space can use the device. */
	ret = devm_iio_device_register(dev, indio_dev);
	if (ret)
		return dev_err_probe(dev, ret, "iio registration failed\n");

	dev_info(dev, "registered %s\n", dev_name(&indio_dev->dev));
	return 0;
}

/* A real chip enters power-down mode (and loses nothing we need). */
static int viio_runtime_suspend(struct device *dev)
{
	dev_dbg(dev, "power down\n");
	return 0;
}

static int viio_runtime_resume(struct device *dev)
{
	dev_dbg(dev, "measurement mode\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(viio_pm_ops, viio_runtime_suspend,
				 viio_runtime_resume, NULL);

static const struct of_device_id viio_of_match[] = {
	{ .compatible = "example,viio-accel" },
	{ }
};
MODULE_DEVICE_TABLE(of, viio_of_match);

static const struct platform_device_id viio_ids[] = {
	{ .name = "viio" },
	{ }
};
MODULE_DEVICE_TABLE(platform, viio_ids);

static struct platform_driver viio_driver = {
	.probe		= viio_probe,
	.id_table	= viio_ids,
	.driver		= {
		.name		= "viio",
		.of_match_table	= viio_of_match,
		.pm		= pm_ptr(&viio_pm_ops),
	},
};

/*
 * Lab only: create the device firmware would describe. A real driver
 * uses module_platform_driver(), module_i2c_driver() or module_spi_driver().
 */
static struct platform_device *viio_pdev;

static int __init viio_init(void)
{
	int ret;

	ret = platform_driver_register(&viio_driver);
	if (ret)
		return ret;
	viio_pdev = platform_device_register_simple("viio", PLATFORM_DEVID_NONE,
						    NULL, 0);
	if (IS_ERR(viio_pdev)) {
		platform_driver_unregister(&viio_driver);
		return PTR_ERR(viio_pdev);
	}
	return 0;
}

static void __exit viio_exit(void)
{
	platform_device_unregister(viio_pdev);
	platform_driver_unregister(&viio_driver);
}

module_init(viio_init);
module_exit(viio_exit);

MODULE_DESCRIPTION("SDK template: IIO accelerometer with triggered buffer");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("IIO_TRIGGERED_BUFFER");
