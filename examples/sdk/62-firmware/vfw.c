// SPDX-License-Identifier: GPL-2.0
/*
 * vfw.c - SDK template: a device that needs a firmware image.
 *
 * Three ways of getting firmware into a driver are shown:
 *
 * 1. At probe time, asynchronously: request_firmware_nowait() returns at
 *    once and calls vfw_fw_ready() when "example/vfw.bin" has been found
 *    (in firmware_class.path if set, then /lib/firmware/updates/$(uname -r),
 *    /lib/firmware/updates, /lib/firmware/$(uname -r), /lib/firmware).
 *    Probe is not blocked while the root file system is not mounted yet.
 *    An optional file ("example/vfw-calib.bin") is requested with
 *    firmware_request_nowarn(): absent is normal, nothing is logged.
 * 2. On demand: writing a file name to the "load" attribute calls the
 *    synchronous request_firmware() (process context, may sleep).
 * 3. Firmware upload (CONFIG_FW_UPLOAD, since 5.19): user space pushes an
 *    image into the device's flash through /sys/class/firmware/vfw-flash/
 *    (loading, data, status, error, remaining_size, cancel); the driver
 *    supplies fw_upload_ops (prepare, write, poll_complete, cancel).
 *
 * Every image is validated (header, size, CRC-32) BEFORE it reaches the
 * hardware: firmware files come from user space and are not trusted.
 *
 * sysfs ABI of the platform device:
 *   fw_version (RO) "major.minor" of the running image, or "none"
 *   fw_state   (RO) "waiting", "running", "failed"
 *   load       (WO) name of a firmware file to load now
 */
#include <linux/completion.h>
#include <linux/crc32.h>
#include <linux/firmware.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/sizes.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/unaligned.h>

#include "vfw.h"

#define VFW_DEFAULT_FW	"example/vfw.bin"
#define VFW_CALIB_FW	"example/vfw-calib.bin"

enum vfw_state { VFW_WAITING, VFW_RUNNING, VFW_FAILED };
static const char *const vfw_state_names[] = {
	[VFW_WAITING] = "waiting", [VFW_RUNNING] = "running",
	[VFW_FAILED] = "failed",
};

struct vfw {
	struct device *dev;
	struct mutex lock;		/* protects state, version, ram */
	enum vfw_state state;
	u16 major, minor;
	u8 *ram;			/* device code memory (simulated) */
	u8 *flash;			/* device flash (firmware upload) */
	u32 flash_len;
	bool upload_cancel;
	struct completion fw_done;	/* async request finished */
	struct fw_upload *fwl;
};

/*
 * Validate an image. Returns the payload length or a negative errno.
 * Never trust the length field: check it against the file size.
 */
static int vfw_validate(struct device *dev, const u8 *data, size_t size)
{
	const struct vfw_header *h = (const void *)data;
	u32 len, crc;

	if (size < VFW_HDR_SIZE || memcmp(h->magic, VFW_MAGIC, 4)) {
		dev_err(dev, "bad firmware header\n");
		return -EINVAL;
	}
	len = get_unaligned_le32(&h->len);
	if (len > VFW_MAX_PAYLOAD || len != size - VFW_HDR_SIZE) {
		dev_err(dev, "bad firmware length %u (file %zu)\n", len, size);
		return -EINVAL;
	}
	crc = ~crc32_le(~0, data + VFW_HDR_SIZE, len);
	if (crc != get_unaligned_le32(&h->crc)) {
		dev_err(dev, "firmware CRC mismatch: %08x\n", crc);
		return -EBADMSG;
	}
	return len;
}

/* "Download" a validated image into the device and start it. */
static int vfw_boot(struct vfw *vf, const struct firmware *fw)
{
	const struct vfw_header *h = (const void *)fw->data;
	int len;

	len = vfw_validate(vf->dev, fw->data, fw->size);
	mutex_lock(&vf->lock);
	if (len < 0) {
		vf->state = VFW_FAILED;
	} else {
		memcpy(vf->ram, fw->data + VFW_HDR_SIZE, len);
		vf->major = get_unaligned_le16(&h->major);
		vf->minor = get_unaligned_le16(&h->minor);
		vf->state = VFW_RUNNING;
		dev_info(vf->dev, "firmware %u.%u running (%d bytes)\n",
			 vf->major, vf->minor, len);
	}
	mutex_unlock(&vf->lock);
	return len < 0 ? len : 0;
}

/*
 * Completion callback of request_firmware_nowait(), run from a workqueue.
 * fw is NULL if the file was not found. It must release_firmware().
 */
static void vfw_fw_ready(const struct firmware *fw, void *context)
{
	struct vfw *vf = context;
	const struct firmware *calib;

	if (!fw) {
		dev_err(vf->dev, "%s not found, device stays idle\n",
			VFW_DEFAULT_FW);
		mutex_lock(&vf->lock);
		vf->state = VFW_FAILED;
		mutex_unlock(&vf->lock);
		goto out;
	}
	vfw_boot(vf, fw);
	release_firmware(fw);	/* the loader's copy is not needed anymore */

	/* Optional data: no "Direct firmware load ... failed" warning. */
	if (firmware_request_nowarn(&calib, VFW_CALIB_FW, vf->dev)) {
		dev_info(vf->dev, "no calibration file, using defaults\n");
	} else {
		dev_info(vf->dev, "calibration: %zu bytes\n", calib->size);
		release_firmware(calib);
	}
out:
	complete(&vf->fw_done);
}

/* ------------------------------------------------------------------ */
/* sysfs                                                               */
/* ------------------------------------------------------------------ */

static ssize_t fw_version_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct vfw *vf = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&vf->lock);
	if (vf->state == VFW_RUNNING)
		ret = sysfs_emit(buf, "%u.%u\n", vf->major, vf->minor);
	else
		ret = sysfs_emit(buf, "none\n");
	mutex_unlock(&vf->lock);
	return ret;
}
static DEVICE_ATTR_RO(fw_version);

static ssize_t fw_state_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct vfw *vf = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", vfw_state_names[READ_ONCE(vf->state)]);
}
static DEVICE_ATTR_RO(fw_state);

/* Synchronous load of a named file, e.g. after a field update. */
static ssize_t load_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	struct vfw *vf = dev_get_drvdata(dev);
	const struct firmware *fw;
	char name[64];
	int ret;

	if (strscpy(name, buf, sizeof(name)) < 0)
		return -EINVAL;
	strim(name);
	if (!name[0] || strstr(name, ".."))	/* stay below the fw dirs */
		return -EINVAL;

	ret = request_firmware(&fw, name, dev);
	if (ret)
		return ret;
	ret = vfw_boot(vf, fw);
	release_firmware(fw);
	return ret ?: count;
}
static DEVICE_ATTR_WO(load);

static struct attribute *vfw_attrs[] = {
	&dev_attr_fw_version.attr,
	&dev_attr_fw_state.attr,
	&dev_attr_load.attr,
	NULL
};
ATTRIBUTE_GROUPS(vfw);

/* ------------------------------------------------------------------ */
/* Firmware upload (flash programming)                                 */
/* ------------------------------------------------------------------ */

/* Whole image received: check it before touching the flash. */
static enum fw_upload_err vfw_up_prepare(struct fw_upload *fwl,
					 const u8 *data, u32 size)
{
	struct vfw *vf = fwl->dd_handle;

	if (size > VFW_HDR_SIZE + VFW_MAX_PAYLOAD)
		return FW_UPLOAD_ERR_INVALID_SIZE;
	if (vfw_validate(vf->dev, data, size) < 0)
		return FW_UPLOAD_ERR_FW_INVALID;
	WRITE_ONCE(vf->upload_cancel, false);
	vf->flash_len = 0;
	return FW_UPLOAD_ERR_NONE;
}

/*
 * Program one chunk; called repeatedly from a kernel worker until all
 * data is written. Writing at most 4 KiB per call keeps "cancel" and
 * remaining_size responsive, as for a real flash page by page.
 */
static enum fw_upload_err vfw_up_write(struct fw_upload *fwl, const u8 *data,
				       u32 offset, u32 size, u32 *written)
{
	struct vfw *vf = fwl->dd_handle;
	u32 chunk = min_t(u32, size, SZ_4K);

	if (READ_ONCE(vf->upload_cancel))
		return FW_UPLOAD_ERR_CANCELED;
	memcpy(vf->flash + offset, data + offset, chunk);
	vf->flash_len = offset + chunk;
	*written = chunk;
	return FW_UPLOAD_ERR_NONE;
}

/* Wait for the device to finish (verify, switch banks...). */
static enum fw_upload_err vfw_up_poll_complete(struct fw_upload *fwl)
{
	struct vfw *vf = fwl->dd_handle;

	dev_info(vf->dev, "flash programmed: %u bytes\n", vf->flash_len);
	return FW_UPLOAD_ERR_NONE;
}

/* "echo 1 > cancel": may be called at any time, must not sleep long. */
static void vfw_up_cancel(struct fw_upload *fwl)
{
	struct vfw *vf = fwl->dd_handle;

	WRITE_ONCE(vf->upload_cancel, true);
}

static const struct fw_upload_ops vfw_upload_ops = {
	.prepare	= vfw_up_prepare,
	.write		= vfw_up_write,
	.poll_complete	= vfw_up_poll_complete,
	.cancel		= vfw_up_cancel,
};

static void vfw_upload_unregister(void *data)
{
	firmware_upload_unregister(data);
}

/* ------------------------------------------------------------------ */
/* probe                                                               */
/* ------------------------------------------------------------------ */

/* Unbind while the async request is pending: wait for its callback. */
static void vfw_wait_fw(void *data)
{
	struct vfw *vf = data;

	wait_for_completion(&vf->fw_done);
}

static int vfw_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct vfw *vf;
	int ret;

	vf = devm_kzalloc(dev, sizeof(*vf), GFP_KERNEL);
	if (!vf)
		return -ENOMEM;
	vf->dev = dev;
	vf->state = VFW_WAITING;
	init_completion(&vf->fw_done);
	ret = devm_mutex_init(dev, &vf->lock);
	if (ret)
		return ret;
	vf->ram = devm_kzalloc(dev, VFW_MAX_PAYLOAD, GFP_KERNEL);
	vf->flash = devm_kzalloc(dev, VFW_HDR_SIZE + VFW_MAX_PAYLOAD,
				 GFP_KERNEL);
	if (!vf->ram || !vf->flash)
		return -ENOMEM;
	platform_set_drvdata(pdev, vf);

	if (IS_ENABLED(CONFIG_FW_UPLOAD)) {
		vf->fwl = firmware_upload_register(THIS_MODULE, dev, "vfw-flash",
						   &vfw_upload_ops, vf);
		if (IS_ERR(vf->fwl))
			return dev_err_probe(dev, PTR_ERR(vf->fwl),
					     "cannot register firmware upload\n");
		ret = devm_add_action_or_reset(dev, vfw_upload_unregister,
					       vf->fwl);
		if (ret)
			return ret;
	}

	/*
	 * devm actions run in reverse order on unbind: this one, added last,
	 * runs first, before the memory the callback uses is freed.
	 */
	ret = devm_add_action(dev, vfw_wait_fw, vf);
	if (ret)
		return ret;
	/*
	 * FW_ACTION_UEVENT: if CONFIG_FW_LOADER_USER_HELPER is set and the
	 * file is missing, a uevent may let a user-space helper provide it.
	 */
	ret = request_firmware_nowait(THIS_MODULE, FW_ACTION_UEVENT,
				      VFW_DEFAULT_FW, dev, GFP_KERNEL, vf,
				      vfw_fw_ready);
	if (ret) {
		complete(&vf->fw_done);
		return dev_err_probe(dev, ret, "cannot request firmware\n");
	}
	return 0;
}

static const struct of_device_id vfw_of_match[] = {
	{ .compatible = "example,vfw" },
	{ }
};
MODULE_DEVICE_TABLE(of, vfw_of_match);

static const struct platform_device_id vfw_ids[] = {
	{ .name = "vfw" },
	{ }
};
MODULE_DEVICE_TABLE(platform, vfw_ids);

static struct platform_driver vfw_driver = {
	.probe		= vfw_probe,
	.id_table	= vfw_ids,
	.driver		= {
		.name		= "vfw",
		.of_match_table	= vfw_of_match,
		.dev_groups	= vfw_groups,
	},
};
module_platform_driver(vfw_driver);

/* modinfo lists the files, initramfs tools copy them (dracut, mkinitramfs). */
MODULE_FIRMWARE(VFW_DEFAULT_FW);
MODULE_FIRMWARE(VFW_CALIB_FW);
MODULE_DESCRIPTION("SDK template: firmware loading and firmware upload");
MODULE_AUTHOR("Thierry GAYET");
MODULE_LICENSE("GPL");
