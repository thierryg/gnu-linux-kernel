// SPDX-License-Identifier: GPL-2.0
/*
 * sdkedu.c - SDK template: a complete PCI driver, for QEMU's "edu" device
 * (hw/misc/edu.c, vendor 0x1234, device 0x11e8, documented in QEMU's
 * docs/specs/edu.rst). Every function gets a character device /dev/sdkeduN.
 *
 * edu BAR0 (1 MiB MMIO):
 *   0x00 ID (0xRRrr00ed)   0x04 liveness (reads ~value)   0x08 factorial
 *   0x20 status: bit 0 computing, bit 7 raise IRQ when the factorial is done
 *   0x24 IRQ status   0x60 IRQ raise   0x64 IRQ acknowledge
 *   0x80 DMA source   0x88 DMA destination   0x90 DMA count
 *   0x98 DMA command: bit 0 start, bit 1 direction (1 = device to RAM),
 *        bit 2 raise IRQ 0x100 when done
 *   device-side DMA buffer: 4 KiB at device address 0x40000;
 *   the DMA engine only drives 28 address bits.
 *
 * What the template shows:
 *   - pcim_enable_device(), pcim_iomap_region(), bus mastering, the
 *     DMA mask, a liveness check before trusting the device;
 *   - pci_alloc_irq_vectors() with MSI-X > MSI > INTx fallback, a hard IRQ
 *     handler that handles shared INTx correctly;
 *   - DMA both ways: a coherent buffer (dma_alloc_coherent(), also mmap()ed
 *     to user space with dma_mmap_coherent()) and streaming mappings
 *     (dma_map_single()/dma_unmap_single() around each read()/write());
 *   - object lifetime when the device can be unbound while its file is open
 *     (kref + "dead" flag), a per-device mutex for the single DMA engine;
 *   - runtime PM with autosuspend (the PCI core does the D-state changes),
 *     sysfs attributes, PCI error recovery callbacks (AER).
 */
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "sdkedu.h"

#define EDU_REG_ID		0x00
#define EDU_REG_LIVENESS	0x04
#define EDU_REG_FACT		0x08
#define EDU_REG_STATUS		0x20
#define  EDU_STATUS_BUSY	BIT(0)
#define  EDU_STATUS_IRQFACT	BIT(7)
#define EDU_REG_IRQ_STATUS	0x24
#define EDU_REG_IRQ_RAISE	0x60
#define EDU_REG_IRQ_ACK		0x64
#define  EDU_IRQ_FACT		BIT(0)
#define  EDU_IRQ_DMA		BIT(8)
#define EDU_REG_DMA_SRC		0x80
#define EDU_REG_DMA_DST		0x88
#define EDU_REG_DMA_CNT		0x90
#define EDU_REG_DMA_CMD		0x98
#define  EDU_DMA_START		BIT(0)
#define  EDU_DMA_FROM_DEV	BIT(1)
#define  EDU_DMA_IRQ		BIT(2)
#define EDU_DEV_BUF		0x40000

#define SDKEDU_TIMEOUT		msecs_to_jiffies(1000)
#define SDKEDU_AUTOSUSPEND_MS	100

static DEFINE_IDA(sdkedu_ida);

struct sdkedu {
	struct pci_dev *pdev;
	void __iomem *bar;
	struct miscdevice misc;
	char name[16];
	int index;
	int irq;
	struct kref ref;		/* the device + every open file */
	/*
	 * 'lock' serializes the users of the factorial unit and of the DMA
	 * engine (one of each) and protects 'dead'. The IRQ handler does not
	 * take it: it only completes the completions and bumps atomic counters.
	 */
	struct mutex lock;
	bool dead;			/* [lock] device unbound, files still open */
	struct completion fact_done, dma_done;
	atomic64_t irqs, dma_bytes;
	atomic_t factorials;
	void *cbuf;			/* coherent buffer (mmap) */
	dma_addr_t cbuf_dma;
	void *sbuf;			/* streaming buffer for read()/write() */
};

static void sdkedu_release_obj(struct kref *ref)
{
	struct sdkedu *edu = container_of(ref, struct sdkedu, ref);
	struct device *dev = &edu->pdev->dev;

	dma_free_coherent(dev, SDKEDU_BUF_SIZE, edu->cbuf, edu->cbuf_dma);
	kfree(edu->sbuf);
	ida_free(&sdkedu_ida, edu->index);
	pci_dev_put(edu->pdev);
	kfree(edu);
}

/*
 * Hard IRQ handler: atomic context, no sleeping, keep it short. With INTx the
 * line may be shared with other devices: read our status and return IRQ_NONE
 * if we did not interrupt.
 */
static irqreturn_t sdkedu_irq(int irq, void *data)
{
	struct sdkedu *edu = data;
	u32 st = ioread32(edu->bar + EDU_REG_IRQ_STATUS);

	if (!st || st == ~0U)		/* not us, or device gone (reads all-ones) */
		return IRQ_NONE;
	iowrite32(st, edu->bar + EDU_REG_IRQ_ACK);
	atomic64_inc(&edu->irqs);
	if (st & EDU_IRQ_FACT)
		complete(&edu->fact_done);
	if (st & EDU_IRQ_DMA)
		complete(&edu->dma_done);
	return IRQ_HANDLED;
}

/* Called with edu->lock held and the device runtime-resumed. */
static int sdkedu_factorial(struct sdkedu *edu, u32 n, u32 *res)
{
	reinit_completion(&edu->fact_done);
	iowrite32(EDU_STATUS_IRQFACT, edu->bar + EDU_REG_STATUS);
	iowrite32(n, edu->bar + EDU_REG_FACT);
	if (!wait_for_completion_timeout(&edu->fact_done, SDKEDU_TIMEOUT))
		return -ETIMEDOUT;
	*res = ioread32(edu->bar + EDU_REG_FACT);
	atomic_inc(&edu->factorials);
	return 0;
}

/* One DMA transfer; addresses are bus addresses or device offsets. */
static int sdkedu_dma(struct sdkedu *edu, u64 src, u64 dst, u32 len, bool from_dev)
{
	reinit_completion(&edu->dma_done);
	writeq(src, edu->bar + EDU_REG_DMA_SRC);
	writeq(dst, edu->bar + EDU_REG_DMA_DST);
	writeq(len, edu->bar + EDU_REG_DMA_CNT);
	/* The writel()/writeq() barriers order the buffer writes before this. */
	writeq(EDU_DMA_START | EDU_DMA_IRQ | (from_dev ? EDU_DMA_FROM_DEV : 0),
	       edu->bar + EDU_REG_DMA_CMD);
	if (!wait_for_completion_timeout(&edu->dma_done, SDKEDU_TIMEOUT))
		return -ETIMEDOUT;
	atomic64_add(len, &edu->dma_bytes);
	return 0;
}

/* Take the lock, check the device is still there, power it up. */
static int sdkedu_get(struct sdkedu *edu)
{
	int ret;

	if (mutex_lock_interruptible(&edu->lock))
		return -ERESTARTSYS;
	if (edu->dead) {
		mutex_unlock(&edu->lock);
		return -ENODEV;
	}
	ret = pm_runtime_resume_and_get(&edu->pdev->dev);
	if (ret)
		mutex_unlock(&edu->lock);
	return ret;
}

static void sdkedu_put(struct sdkedu *edu)
{
	pm_runtime_mark_last_busy(&edu->pdev->dev);
	pm_runtime_put_autosuspend(&edu->pdev->dev);
	mutex_unlock(&edu->lock);
}

/* ---- character device ----------------------------------------------------- */

static int sdkedu_open(struct inode *inode, struct file *file)
{
	struct sdkedu *edu = container_of(file->private_data, struct sdkedu, misc);

	/* misc_open() runs under misc_mtx: remove() cannot run misc_deregister now. */
	kref_get(&edu->ref);
	file->private_data = edu;
	return 0;
}

static int sdkedu_release(struct inode *inode, struct file *file)
{
	struct sdkedu *edu = file->private_data;

	kref_put(&edu->ref, sdkedu_release_obj);
	return 0;
}

/* read(): device buffer -> RAM by DMA (streaming mapping) -> user. */
static ssize_t sdkedu_read(struct file *file, char __user *ubuf, size_t count,
			   loff_t *ppos)
{
	struct sdkedu *edu = file->private_data;
	struct device *dev = &edu->pdev->dev;
	dma_addr_t dma;
	size_t len;
	int ret;

	if (*ppos >= SDKEDU_BUF_SIZE)
		return 0;
	len = min_t(size_t, count, SDKEDU_BUF_SIZE - *ppos);
	ret = sdkedu_get(edu);
	if (ret)
		return ret;
	/* The CPU gives the buffer to the device until dma_unmap_single(). */
	dma = dma_map_single(dev, edu->sbuf, len, DMA_FROM_DEVICE);
	ret = dma_mapping_error(dev, dma);
	if (ret)
		goto out;
	ret = sdkedu_dma(edu, EDU_DEV_BUF + *ppos, dma, len, true);
	dma_unmap_single(dev, dma, len, DMA_FROM_DEVICE);
	if (ret)
		goto out;
	if (copy_to_user(ubuf, edu->sbuf, len)) {
		ret = -EFAULT;
		goto out;
	}
	*ppos += len;
	ret = len;
out:
	sdkedu_put(edu);
	return ret;
}

/* write(): user -> RAM -> device buffer by DMA. */
static ssize_t sdkedu_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	struct sdkedu *edu = file->private_data;
	struct device *dev = &edu->pdev->dev;
	dma_addr_t dma;
	size_t len;
	int ret;

	if (*ppos >= SDKEDU_BUF_SIZE)
		return -ENOSPC;
	len = min_t(size_t, count, SDKEDU_BUF_SIZE - *ppos);
	ret = sdkedu_get(edu);
	if (ret)
		return ret;
	if (copy_from_user(edu->sbuf, ubuf, len)) {
		ret = -EFAULT;
		goto out;
	}
	dma = dma_map_single(dev, edu->sbuf, len, DMA_TO_DEVICE);
	ret = dma_mapping_error(dev, dma);
	if (ret)
		goto out;
	ret = sdkedu_dma(edu, dma, EDU_DEV_BUF + *ppos, len, false);
	dma_unmap_single(dev, dma, len, DMA_TO_DEVICE);
	if (ret)
		goto out;
	*ppos += len;
	ret = len;
out:
	sdkedu_put(edu);
	return ret;
}

static loff_t sdkedu_llseek(struct file *file, loff_t off, int whence)
{
	return fixed_size_llseek(file, off, whence, SDKEDU_BUF_SIZE);
}

/* mmap(): the coherent buffer, shared by the CPU and the device. */
static int sdkedu_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct sdkedu *edu = file->private_data;

	if (vma->vm_pgoff || vma->vm_end - vma->vm_start > SDKEDU_BUF_SIZE)
		return -EINVAL;
	/* The pages stay valid while mapped: the kref holds the buffer. */
	return dma_mmap_coherent(&edu->pdev->dev, vma, edu->cbuf, edu->cbuf_dma,
				 vma->vm_end - vma->vm_start);
}

static long sdkedu_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct sdkedu *edu = file->private_data;
	void __user *argp = (void __user *)arg;
	struct sdkedu_stats st = {};
	struct sdkedu_dma d;
	u32 n, res;
	int ret;

	switch (cmd) {
	case SDKEDU_IOC_FACTORIAL:
		if (get_user(n, (u32 __user *)argp))
			return -EFAULT;
		ret = sdkedu_get(edu);
		if (ret)
			return ret;
		ret = sdkedu_factorial(edu, n, &res);
		sdkedu_put(edu);
		if (ret)
			return ret;
		return put_user(res, (u32 __user *)argp);
	case SDKEDU_IOC_DMA_TO_DEV:
	case SDKEDU_IOC_DMA_FROM_DEV:
		if (copy_from_user(&d, argp, sizeof(d)))
			return -EFAULT;
		if (!d.len || d.len > SDKEDU_BUF_SIZE ||
		    d.offset > SDKEDU_BUF_SIZE - d.len)
			return -EINVAL;
		ret = sdkedu_get(edu);
		if (ret)
			return ret;
		if (cmd == SDKEDU_IOC_DMA_TO_DEV)
			ret = sdkedu_dma(edu, edu->cbuf_dma + d.offset,
					 EDU_DEV_BUF + d.offset, d.len, false);
		else
			ret = sdkedu_dma(edu, EDU_DEV_BUF + d.offset,
					 edu->cbuf_dma + d.offset, d.len, true);
		sdkedu_put(edu);
		return ret;
	case SDKEDU_IOC_GET_STATS:
		st.irqs = atomic64_read(&edu->irqs);
		st.dma_bytes = atomic64_read(&edu->dma_bytes);
		st.factorials = atomic_read(&edu->factorials);
		st.irq_type = edu->pdev->msix_enabled ? 2 : edu->pdev->msi_enabled ? 1 : 0;
		return copy_to_user(argp, &st, sizeof(st)) ? -EFAULT : 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations sdkedu_fops = {
	.owner = THIS_MODULE,
	.open = sdkedu_open,
	.release = sdkedu_release,
	.read = sdkedu_read,
	.write = sdkedu_write,
	.llseek = sdkedu_llseek,
	.mmap = sdkedu_mmap,
	.unlocked_ioctl = sdkedu_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

/* ---- sysfs: /sys/bus/pci/devices/<BDF>/{factorial,irqs,irq_type,devnode} -- */

static ssize_t factorial_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct sdkedu *edu = dev_get_drvdata(dev);
	u32 n, res;
	int ret;

	ret = kstrtou32(buf, 0, &n);
	if (ret)
		return ret;
	ret = sdkedu_get(edu);
	if (ret)
		return ret;
	ret = sdkedu_factorial(edu, n, &res);
	sdkedu_put(edu);
	return ret ? ret : count;
}

static ssize_t factorial_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct sdkedu *edu = dev_get_drvdata(dev);
	u32 v;
	int ret;

	ret = sdkedu_get(edu);
	if (ret)
		return ret;
	v = ioread32(edu->bar + EDU_REG_FACT);
	sdkedu_put(edu);
	return sysfs_emit(buf, "%u\n", v);
}
static DEVICE_ATTR_RW(factorial);

static ssize_t irqs_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct sdkedu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%lld\n", atomic64_read(&edu->irqs));
}
static DEVICE_ATTR_RO(irqs);

static ssize_t irq_type_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct pci_dev *pdev = to_pci_dev(dev);

	return sysfs_emit(buf, "%s\n", pdev->msix_enabled ? "MSI-X" :
			  pdev->msi_enabled ? "MSI" : "INTx");
}
static DEVICE_ATTR_RO(irq_type);

static ssize_t devnode_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct sdkedu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "/dev/%s\n", edu->name);
}
static DEVICE_ATTR_RO(devnode);

static struct attribute *sdkedu_attrs[] = {
	&dev_attr_factorial.attr,
	&dev_attr_irqs.attr,
	&dev_attr_irq_type.attr,
	&dev_attr_devnode.attr,
	NULL
};
ATTRIBUTE_GROUPS(sdkedu);

/* ---- probe / remove --------------------------------------------------------- */

static int sdkedu_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct sdkedu *edu;
	u32 ident, live;
	int ret, nvec;

	/* Managed enable: disabled again automatically on unbind/failure. */
	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;

	edu = kzalloc_obj(*edu);
	if (!edu)
		return -ENOMEM;
	edu->pdev = pci_dev_get(pdev);
	kref_init(&edu->ref);
	mutex_init(&edu->lock);
	init_completion(&edu->fact_done);
	init_completion(&edu->dma_done);
	edu->index = ida_alloc(&sdkedu_ida, GFP_KERNEL);
	if (edu->index < 0) {
		ret = edu->index;
		pci_dev_put(pdev);
		kfree(edu);
		return ret;
	}
	/* From here on, kref_put() undoes all of the above (and the buffers). */

	/* Request + map BAR0 ("sdkedu" shows in /proc/iomem). Managed. */
	edu->bar = pcim_iomap_region(pdev, 0, "sdkedu");
	if (IS_ERR(edu->bar)) {
		ret = dev_err_probe(dev, PTR_ERR(edu->bar), "BAR0\n");
		goto err_put;
	}
	ident = ioread32(edu->bar + EDU_REG_ID);
	iowrite32(0x12345678, edu->bar + EDU_REG_LIVENESS);
	live = ioread32(edu->bar + EDU_REG_LIVENESS);
	if ((ident & 0xff) != 0xed || live != ~0x12345678U) {
		ret = dev_err_probe(dev, -ENODEV, "not an edu (id %#x)\n", ident);
		goto err_put;
	}

	/* The DMA engine drives 28 address bits: allocations must respect it. */
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(28));
	if (ret) {
		dev_err(dev, "no usable 28-bit DMA\n");
		goto err_put;
	}
	pci_set_master(pdev);
	edu->cbuf = dma_alloc_coherent(dev, SDKEDU_BUF_SIZE, &edu->cbuf_dma,
				       GFP_KERNEL);
	/*
	 * Streaming buffer: dma_map_single() of plain kmalloc() memory fails if
	 * the page is above the mask and there is neither an IOMMU nor swiotlb
	 * to bounce through (a 1 GiB guest has no swiotlb): GFP_DMA keeps it low.
	 */
	edu->sbuf = kmalloc(SDKEDU_BUF_SIZE, GFP_KERNEL | GFP_DMA);
	if (!edu->cbuf || !edu->sbuf) {
		ret = -ENOMEM;
		goto err_put;
	}

	/* One vector: MSI-X if present, else MSI, else legacy INTx. Managed. */
	nvec = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_ALL_TYPES);
	if (nvec < 0) {
		ret = nvec;
		goto err_put;
	}
	edu->irq = pci_irq_vector(pdev, 0);
	/* Not devm: it must be freed in remove() BEFORE the last kref_put(). */
	ret = request_irq(edu->irq, sdkedu_irq,
			  pdev->msi_enabled || pdev->msix_enabled ? 0 : IRQF_SHARED,
			  "sdkedu", edu);
	if (ret)
		goto err_put;

	pci_set_drvdata(pdev, edu);
	snprintf(edu->name, sizeof(edu->name), "sdkedu%d", edu->index);
	edu->misc.minor = MISC_DYNAMIC_MINOR;
	edu->misc.name = edu->name;
	edu->misc.fops = &sdkedu_fops;
	edu->misc.parent = dev;
	edu->misc.mode = 0600;
	ret = misc_register(&edu->misc);
	if (ret)
		goto err_irq;

	/*
	 * Runtime PM: the PCI core resumed the device and took a reference
	 * before probe(); drop it so the device can suspend. User space (or
	 * pm_runtime_allow()) still has to allow it: power/control = auto.
	 */
	pm_runtime_set_autosuspend_delay(dev, SDKEDU_AUTOSUSPEND_MS);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_put_noidle(dev);

	dev_info(dev, "/dev/%s: edu v%u.%u, %s irq %d, coherent buf at %pad\n",
		 edu->name, ident >> 24, (ident >> 16) & 0xff,
		 pdev->msix_enabled ? "MSI-X" : pdev->msi_enabled ? "MSI" : "INTx",
		 edu->irq, &edu->cbuf_dma);
	return 0;

err_irq:
	free_irq(edu->irq, edu);
err_put:
	kref_put(&edu->ref, sdkedu_release_obj);
	return ret;
}

static void sdkedu_remove(struct pci_dev *pdev)
{
	struct sdkedu *edu = pci_get_drvdata(pdev);

	/* Balance the put_noidle() of probe; the core resumed the device. */
	pm_runtime_get_noresume(&pdev->dev);
	pm_runtime_dont_use_autosuspend(&pdev->dev);

	mutex_lock(&edu->lock);
	edu->dead = true;		/* open files now get -ENODEV */
	mutex_unlock(&edu->lock);
	misc_deregister(&edu->misc);	/* no new open() */
	free_irq(edu->irq, edu);
	/* BAR, vectors, enable: released by devres after this function. */
	kref_put(&edu->ref, sdkedu_release_obj);
}

/* Runtime PM: the PCI core saves config space and enters D3hot after this. */
static int sdkedu_runtime_suspend(struct device *dev)
{
	dev_dbg(dev, "runtime suspend\n");
	return 0;
}

static int sdkedu_runtime_resume(struct device *dev)
{
	dev_dbg(dev, "runtime resume\n");
	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(sdkedu_pm_ops, sdkedu_runtime_suspend,
				 sdkedu_runtime_resume, NULL);

/*
 * PCI error recovery (Documentation/PCI/pci-error-recovery.rst), called by
 * AER/DPC/EEH when the link reports an error: stop I/O, wait for the slot
 * reset, re-initialize, resume. (Not exercised in the lab: no AER there.)
 */
static pci_ers_result_t sdkedu_error_detected(struct pci_dev *pdev,
					      pci_channel_state_t state)
{
	dev_warn(&pdev->dev, "PCI error detected, state %d\n", state);
	if (state == pci_channel_io_perm_failure)
		return PCI_ERS_RESULT_DISCONNECT;
	return PCI_ERS_RESULT_NEED_RESET;
}

static pci_ers_result_t sdkedu_slot_reset(struct pci_dev *pdev)
{
	pci_restore_state(pdev);
	pci_set_master(pdev);
	return PCI_ERS_RESULT_RECOVERED;
}

static void sdkedu_resume(struct pci_dev *pdev)
{
	dev_info(&pdev->dev, "PCI error recovery done\n");
}

static const struct pci_error_handlers sdkedu_err_handlers = {
	.error_detected = sdkedu_error_detected,
	.slot_reset = sdkedu_slot_reset,
	.resume = sdkedu_resume,
};

static const struct pci_device_id sdkedu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },	/* PCI_VDEVICE(vendor, dev) for known vendors */
	{ }
};
MODULE_DEVICE_TABLE(pci, sdkedu_ids);

static struct pci_driver sdkedu_driver = {
	.name = "sdkedu",
	.id_table = sdkedu_ids,
	.probe = sdkedu_probe,
	.remove = sdkedu_remove,
	.err_handler = &sdkedu_err_handlers,
	.dev_groups = sdkedu_groups,	/* not .driver.dev_groups: PCI copies this one */
	.driver.pm = pm_ptr(&sdkedu_pm_ops),
};
module_pci_driver(sdkedu_driver);

MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("SDK template: PCI driver (MMIO, MSI, DMA, char device, runtime PM)");
MODULE_LICENSE("GPL");
