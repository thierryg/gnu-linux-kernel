// SPDX-License-Identifier: GPL-2.0
/*
 * edu.c - PCI driver for QEMU's "edu" educational device (1234:11e8),
 * specification in QEMU docs/specs/edu.rst. Start QEMU with "-device edu".
 *
 * Shows the 7.3 PCI driver pattern, everything device-managed (devres):
 *   pcim_enable_device()          enable, disabled again on unbind
 *   pcim_iomap_region()           request + ioremap BAR0 (6.11+ API)
 *   dma_set_mask_and_coherent()   the device only drives 28 address bits
 *   pci_alloc_irq_vectors()       one MSI vector, INTx as fallback
 *   devm_request_irq()            handler acknowledges the interrupt status
 *   dmam_alloc_coherent()         a coherent buffer for the DMA engine
 * and exposes the device through sysfs attributes (pci_driver.dev_groups).
 */
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/interrupt.h>
#include <linux/dma-mapping.h>
#include <linux/completion.h>
#include <linux/mutex.h>
#include <linux/io-64-nonatomic-lo-hi.h>

#define EDU_VENDOR	0x1234
#define EDU_DEVICE	0x11e8

/* BAR0 register map (edu.rst) */
#define EDU_ID		0x00	/* RO 0xRRrr00ed: major.minor + "ed" */
#define EDU_LIVE	0x04	/* RW reads back ~value */
#define EDU_FACT	0x08	/* RW write n, read n! */
#define EDU_STATUS	0x20	/* bit0: computing (RO), bit7: IRQ when done */
#define EDU_IRQ_STATUS	0x24	/* RO pending interrupt bits */
#define EDU_IRQ_RAISE	0x60	/* WO OR into the status, raise IRQ */
#define EDU_IRQ_ACK	0x64	/* WO clear bits, lower IRQ when 0 */
#define EDU_DMA_SRC	0x80	/* RW 64-bit */
#define EDU_DMA_DST	0x88	/* RW 64-bit */
#define EDU_DMA_CNT	0x90	/* RW 64-bit, bytes */
#define EDU_DMA_CMD	0x98	/* RW bit0 start, bit1 dir (1: to RAM), bit2 IRQ */

#define EDU_ST_COMPUTING	0x01
#define EDU_ST_IRQ_FACT		0x80
#define EDU_IRQ_FACT		0x00000001	/* factorial done */
#define EDU_IRQ_DMA		0x00000100	/* DMA done */
#define EDU_DMA_START		0x1
#define EDU_DMA_TO_RAM		0x2
#define EDU_DMA_IRQ		0x4
#define EDU_BUF_OFF		0x40000		/* device-internal 4 KiB buffer */
#define EDU_BUF_SIZE		4096

struct edu {
	struct pci_dev *pdev;
	void __iomem *regs;
	struct mutex lock;		/* one operation at a time */
	struct completion fact_done, dma_done;
	u32 fact_result;
	atomic_t irqs, user_irqs;
	void *buf;			/* CPU address of the DMA buffer */
	dma_addr_t buf_dma;		/* bus address given to the device */
};

static irqreturn_t edu_irq(int irq, void *data)
{
	struct edu *edu = data;
	u32 st = ioread32(edu->regs + EDU_IRQ_STATUS);

	if (!st)
		return IRQ_NONE;	/* shared INTx line, not ours */
	/* Mandatory even with MSI: the device keeps the bits otherwise. */
	iowrite32(st, edu->regs + EDU_IRQ_ACK);
	atomic_inc(&edu->irqs);
	if (st & EDU_IRQ_FACT)
		complete(&edu->fact_done);
	if (st & EDU_IRQ_DMA)
		complete(&edu->dma_done);
	if (st & ~(EDU_IRQ_FACT | EDU_IRQ_DMA))
		atomic_inc(&edu->user_irqs);
	return IRQ_HANDLED;
}

static int edu_factorial(struct edu *edu, u32 n, u32 *res)
{
	guard(mutex)(&edu->lock);
	reinit_completion(&edu->fact_done);
	iowrite32(EDU_ST_IRQ_FACT, edu->regs + EDU_STATUS);
	iowrite32(n, edu->regs + EDU_FACT);	/* starts the computation */
	if (!wait_for_completion_timeout(&edu->fact_done, HZ))
		return -ETIMEDOUT;
	*res = ioread32(edu->regs + EDU_FACT);
	return 0;
}

/* One transfer by the device's DMA engine, completion signalled by IRQ. */
static int edu_dma(struct edu *edu, u64 src, u64 dst, u32 len, u32 dir)
{
	lockdep_assert_held(&edu->lock);
	reinit_completion(&edu->dma_done);
	writeq(src, edu->regs + EDU_DMA_SRC);
	writeq(dst, edu->regs + EDU_DMA_DST);
	writeq(len, edu->regs + EDU_DMA_CNT);
	iowrite32(EDU_DMA_START | EDU_DMA_IRQ | dir, edu->regs + EDU_DMA_CMD);
	if (!wait_for_completion_timeout(&edu->dma_done, HZ))
		return -ETIMEDOUT;
	return 0;
}

/* RAM -> device buffer -> RAM (other half), then compare. */
static int edu_dma_roundtrip(struct edu *edu, u32 len)
{
	u8 *src = edu->buf, *dst = edu->buf + EDU_BUF_SIZE / 2;
	int i, err;

	if (!len || len > EDU_BUF_SIZE / 2)
		return -EINVAL;
	guard(mutex)(&edu->lock);
	for (i = 0; i < len; i++)
		src[i] = i * 7 + 3;
	memset(dst, 0, len);
	err = edu_dma(edu, edu->buf_dma, EDU_BUF_OFF, len, 0);
	if (!err)
		err = edu_dma(edu, EDU_BUF_OFF, edu->buf_dma + EDU_BUF_SIZE / 2,
			      len, EDU_DMA_TO_RAM);
	if (err)
		return err;
	if (memcmp(src, dst, len))
		return -EIO;
	dev_info(&edu->pdev->dev, "DMA round trip of %u bytes OK (bus addr %pad)\n",
		 len, &edu->buf_dma);
	return 0;
}

/* ---- sysfs: /sys/bus/pci/devices/<BDF>/{ident,liveness,factorial,...} ---- */

static ssize_t ident_show(struct device *dev, struct device_attribute *a,
			  char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%08x\n", ioread32(edu->regs + EDU_ID));
}
static DEVICE_ATTR_RO(ident);

static ssize_t liveness_store(struct device *dev, struct device_attribute *a,
			      const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	u32 v;
	int err = kstrtou32(buf, 0, &v);

	if (err)
		return err;
	iowrite32(v, edu->regs + EDU_LIVE);
	return count;
}

static ssize_t liveness_show(struct device *dev, struct device_attribute *a,
			     char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "0x%08x\n", ioread32(edu->regs + EDU_LIVE));
}
static DEVICE_ATTR_RW(liveness);

static ssize_t factorial_store(struct device *dev, struct device_attribute *a,
			       const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	u32 n, res;
	int err = kstrtou32(buf, 0, &n);

	if (err)
		return err;
	err = edu_factorial(edu, n, &res);
	if (err)
		return err;
	WRITE_ONCE(edu->fact_result, res);
	return count;
}

static ssize_t factorial_show(struct device *dev, struct device_attribute *a,
			      char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", READ_ONCE(edu->fact_result));
}
static DEVICE_ATTR_RW(factorial);

static ssize_t dma_test_store(struct device *dev, struct device_attribute *a,
			      const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	u32 len;
	int err = kstrtou32(buf, 0, &len);

	if (err)
		return err;
	err = edu_dma_roundtrip(edu, len);
	return err ? err : count;
}
static DEVICE_ATTR_WO(dma_test);

static ssize_t raise_irq_store(struct device *dev, struct device_attribute *a,
			       const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	u32 v;
	int err = kstrtou32(buf, 0, &v);

	if (err)
		return err;
	iowrite32(v, edu->regs + EDU_IRQ_RAISE);	/* software interrupt */
	return count;
}
static DEVICE_ATTR_WO(raise_irq);

static ssize_t irq_count_show(struct device *dev, struct device_attribute *a,
			      char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "total %d raised-by-user %d\n",
			  atomic_read(&edu->irqs), atomic_read(&edu->user_irqs));
}
static DEVICE_ATTR_RO(irq_count);

static struct attribute *edu_attrs[] = {
	&dev_attr_ident.attr,
	&dev_attr_liveness.attr,
	&dev_attr_factorial.attr,
	&dev_attr_dma_test.attr,
	&dev_attr_raise_irq.attr,
	&dev_attr_irq_count.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct edu *edu;
	u32 ident;
	int err, nvec;

	edu = devm_kzalloc(dev, sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	edu->pdev = pdev;
	mutex_init(&edu->lock);
	init_completion(&edu->fact_done);
	init_completion(&edu->dma_done);

	err = pcim_enable_device(pdev);
	if (err)
		return dev_err_probe(dev, err, "cannot enable device\n");

	edu->regs = pcim_iomap_region(pdev, 0, KBUILD_MODNAME);
	if (IS_ERR(edu->regs))
		return dev_err_probe(dev, PTR_ERR(edu->regs), "BAR0\n");

	ident = ioread32(edu->regs + EDU_ID);
	if ((ident & 0xff) != 0xed)
		return dev_err_probe(dev, -ENODEV, "bad ident 0x%08x\n", ident);

	/* Liveness check: the device must return the complement. */
	iowrite32(0x12345678, edu->regs + EDU_LIVE);
	if (ioread32(edu->regs + EDU_LIVE) != ~0x12345678U)
		return dev_err_probe(dev, -EIO, "liveness check failed\n");

	err = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(28));
	if (err)
		return dev_err_probe(dev, err, "no usable 28-bit DMA\n");
	pci_set_master(pdev);		/* allow the device to issue DMA (and MSI) */

	edu->buf = dmam_alloc_coherent(dev, EDU_BUF_SIZE, &edu->buf_dma,
				       GFP_KERNEL);
	if (!edu->buf)
		return -ENOMEM;

	/* Managed implicitly because of pcim_enable_device(). */
	nvec = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI | PCI_IRQ_INTX);
	if (nvec < 0)
		return dev_err_probe(dev, nvec, "no IRQ vector\n");
	err = devm_request_irq(dev, pci_irq_vector(pdev, 0), edu_irq,
			       pdev->msi_enabled ? 0 : IRQF_SHARED,
			       KBUILD_MODNAME, edu);
	if (err)
		return dev_err_probe(dev, err, "request_irq\n");

	pci_set_drvdata(pdev, edu);
	dev_info(dev, "edu v%u.%u, BAR0 %pR, IRQ %d (%s), DMA buffer %pad\n",
		 ident >> 24, (ident >> 16) & 0xff, &pdev->resource[0],
		 pci_irq_vector(pdev, 0), pdev->msi_enabled ? "MSI" : "INTx",
		 &edu->buf_dma);
	return 0;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);

	/* Everything else is released by devres after this returns. */
	dev_info(&pdev->dev, "removed after %d interrupts\n",
		 atomic_read(&edu->irqs));
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(EDU_VENDOR, EDU_DEVICE) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);	/* -> modules.alias, autoload */

static struct pci_driver edu_driver = {
	.name		= KBUILD_MODNAME,
	.id_table	= edu_ids,
	.probe		= edu_probe,
	.remove		= edu_remove,
	.dev_groups	= edu_groups,
};
module_pci_driver(edu_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Driver for the QEMU edu PCI device");
