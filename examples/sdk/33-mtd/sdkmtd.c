// SPDX-License-Identifier: GPL-2.0
/*
 * sdkmtd.c - SDK template: an MTD (raw flash) driver.
 *
 * MTD (drivers/mtd/) is the subsystem for raw flash: memory that is read
 * like RAM, written in units of 'writesize', and can only be set back to
 * all-ones by erasing whole 'erasesize' blocks. Unlike a block device there
 * is no FTL: the users (UBI, JFFS2, mtdchar /dev/mtdN, mtdblock) know about
 * erase blocks. A driver fills a struct mtd_info (geometry + _read/_write/
 * _erase) and calls mtd_device_register() with its partition table; the core
 * creates one MTD device per partition (mtd0, mtd1...), /dev/mtdN, sysfs.
 *
 * The flash here is NOR-like and kept in RAM (vmalloc): writesize 1, erase
 * blocks of 64 KiB, and the NOR rule that a write can only clear bits
 * (new = old & data): writing over non-erased data gives the AND of both,
 * exactly what a real NOR chip does. Each erase block counts its erase
 * cycles (sysfs: erase_cycles), the quantity wear leveling (UBI) evens out.
 *
 * A real driver replaces the memcpy/memset by chip commands (or uses the
 * spi-nor / CFI / raw NAND frameworks, which provide mtd_info themselves).
 */
#include <linux/device/faux.h>
#include <linux/module.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/partitions.h>
#include <linux/mutex.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>

static unsigned int size_kib = 1024;
module_param(size_kib, uint, 0444);
MODULE_PARM_DESC(size_kib, "flash size in KiB (multiple of 64, >= 512)");

#define SDKMTD_ERASESIZE	SZ_64K

struct sdkmtd {
	struct mtd_info mtd;
	struct mutex lock;	/* protects the array and the counters */
	u8 *mem;
	unsigned int *erase_cycles;
};

static struct faux_device *sdkmtd_fdev;

/* Default partitions; "mtdparts=" or a DT "partitions" node can override. */
static const struct mtd_partition sdkmtd_parts[] = {
	{ .name = "boot", .offset = 0, .size = 4 * SDKMTD_ERASESIZE,
	  .mask_flags = MTD_WRITEABLE },		/* read-only partition */
	{ .name = "data", .offset = MTDPART_OFS_APPEND, .size = MTDPART_SIZ_FULL },
};

/*
 * _read(): process context, may sleep. The core has already checked that
 * [from, from + len) is inside the device. Report the bytes read in *retlen.
 */
static int sdkmtd_read(struct mtd_info *mtd, loff_t from, size_t len,
		       size_t *retlen, u_char *buf)
{
	struct sdkmtd *f = mtd->priv;

	mutex_lock(&f->lock);
	memcpy(buf, f->mem + from, len);
	mutex_unlock(&f->lock);
	*retlen = len;
	return 0;
}

/* _write(): NOR programming can only turn 1 bits into 0 bits. */
static int sdkmtd_write(struct mtd_info *mtd, loff_t to, size_t len,
			size_t *retlen, const u_char *buf)
{
	struct sdkmtd *f = mtd->priv;
	size_t i;

	mutex_lock(&f->lock);
	for (i = 0; i < len; i++)
		f->mem[to + i] &= buf[i];
	mutex_unlock(&f->lock);
	*retlen = len;
	return 0;
}

/*
 * _erase(): addr and len are multiples of erasesize (checked by the core).
 * Synchronous: return 0 when done (since 4.17 there is no completion
 * callback any more); on failure set instr->fail_addr and return -EIO.
 */
static int sdkmtd_erase(struct mtd_info *mtd, struct erase_info *instr)
{
	struct sdkmtd *f = mtd->priv;
	u64 blk;

	mutex_lock(&f->lock);
	memset(f->mem + instr->addr, 0xff, instr->len);
	for (blk = instr->addr; blk < instr->addr + instr->len; blk += mtd->erasesize)
		f->erase_cycles[div_u64(blk, mtd->erasesize)]++;
	mutex_unlock(&f->lock);
	return 0;
}

/* /sys/devices/faux/sdkmtd/erase_cycles: one count per erase block. */
static ssize_t erase_cycles_show(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct sdkmtd *f = dev_get_drvdata(dev);
	unsigned int i, n = f->mtd.size / f->mtd.erasesize;
	ssize_t len = 0;

	mutex_lock(&f->lock);
	for (i = 0; i < n; i++)
		len += sysfs_emit_at(buf, len, "%u%c", f->erase_cycles[i],
				     i == n - 1 ? '\n' : ' ');
	mutex_unlock(&f->lock);
	return len;
}
static DEVICE_ATTR_RO(erase_cycles);

static struct attribute *sdkmtd_attrs[] = {
	&dev_attr_erase_cycles.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkmtd);

static void sdkmtd_free(void *data)
{
	struct sdkmtd *f = data;

	vfree(f->mem);
	kfree(f->erase_cycles);
}

static int sdkmtd_probe(struct faux_device *fdev)
{
	struct device *dev = &fdev->dev;
	struct mtd_info *mtd;
	struct sdkmtd *f;
	u64 size = (u64)size_kib * SZ_1K;
	int ret;

	f = devm_kzalloc(dev, sizeof(*f), GFP_KERNEL);
	if (!f)
		return -ENOMEM;
	mutex_init(&f->lock);
	ret = devm_add_action(dev, sdkmtd_free, f);
	if (ret)
		return ret;
	f->mem = vmalloc(size);
	f->erase_cycles = kcalloc(div_u64(size, SDKMTD_ERASESIZE),
				  sizeof(*f->erase_cycles), GFP_KERNEL);
	if (!f->mem || !f->erase_cycles)
		return -ENOMEM;
	memset(f->mem, 0xff, size);		/* a new chip comes erased */
	dev_set_drvdata(dev, f);

	mtd = &f->mtd;
	mtd->name = "sdkmtd";
	mtd->type = MTD_NORFLASH;
	mtd->flags = MTD_CAP_NORFLASH;		/* MTD_WRITEABLE | MTD_BIT_WRITEABLE */
	mtd->size = size;
	mtd->erasesize = SDKMTD_ERASESIZE;
	mtd->writesize = 1;			/* NOR: any byte */
	mtd->writebufsize = 64;
	mtd->owner = THIS_MODULE;
	mtd->dev.parent = dev;
	mtd->priv = f;
	mtd->_read = sdkmtd_read;
	mtd->_write = sdkmtd_write;
	mtd->_erase = sdkmtd_erase;

	/* Registers the master's partitions: mtd0 "boot", mtd1 "data". */
	ret = mtd_device_register(mtd, sdkmtd_parts, ARRAY_SIZE(sdkmtd_parts));
	if (ret)
		return dev_err_probe(dev, ret, "mtd_device_register\n");
	dev_info(dev, "%llu KiB NOR flash, %u KiB erase blocks\n", size >> 10,
		 SDKMTD_ERASESIZE >> 10);
	return 0;
}

/* faux remove: unregister before the memory goes (devm runs after this). */
static void sdkmtd_remove(struct faux_device *fdev)
{
	struct sdkmtd *f = dev_get_drvdata(&fdev->dev);

	WARN_ON(mtd_device_unregister(&f->mtd));	/* -EBUSY if still in use */
}

static const struct faux_device_ops sdkmtd_ops = {
	.probe = sdkmtd_probe,
	.remove = sdkmtd_remove,
};

static int __init sdkmtd_init(void)
{
	if (size_kib < 512 || size_kib % 64)
		return -EINVAL;
	sdkmtd_fdev = faux_device_create_with_groups("sdkmtd", NULL, &sdkmtd_ops,
						     sdkmtd_groups);
	return sdkmtd_fdev ? 0 : -ENODEV;
}

static void __exit sdkmtd_exit(void)
{
	faux_device_destroy(sdkmtd_fdev);
}

module_init(sdkmtd_init);
module_exit(sdkmtd_exit);
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: MTD driver for a RAM-backed NOR flash");
MODULE_LICENSE("GPL");
