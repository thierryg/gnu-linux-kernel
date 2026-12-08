// SPDX-License-Identifier: GPL-2.0
/*
 * edu_svc.c - kernel services on a real (emulated) PCI device: QEMU's "edu"
 * (docs/specs/edu.rst in the QEMU tree; vendor 0x1234, device 0x11e8).
 * Part VI writes the complete driver; this one only exercises:
 *   - MMIO through ioread32/iowrite32 on BAR 0,
 *   - an MSI (or INTx) interrupt with a hard and a threaded handler,
 *   - completions to wait for the device,
 *   - coherent DMA (dma_alloc_coherent) and streaming DMA (dma_map_single),
 *     with the device's 28-bit DMA limit (dma_set_mask_and_coherent).
 *
 * At probe it runs a self-test; "echo N > /sys/bus/pci/devices/.../raise"
 * raises N interrupts later (used to watch /proc/interrupts and affinity).
 */
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/interrupt.h>
#include <linux/dma-mapping.h>
#include <linux/completion.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/ktime.h>

#define EDU_IDENT	0x00	/* 0xRRrr00ed: major, minor revision */
#define EDU_LIVENESS	0x04	/* reads back the bitwise inverse */
#define EDU_FACT	0x08	/* write n, read n! */
#define EDU_STATUS	0x20	/* bit 0: computing, bit 7: IRQ when done */
#define EDU_IRQ_STATUS	0x24
#define EDU_IRQ_RAISE	0x60
#define EDU_IRQ_ACK	0x64
#define EDU_DMA_SRC	0x80
#define EDU_DMA_DST	0x88
#define EDU_DMA_COUNT	0x90
#define EDU_DMA_CMD	0x98	/* bit 0 start, bit 1 EDU->RAM, bit 2 IRQ */
#define EDU_BUF		0x40000	/* device-side 4 KiB DMA buffer */
#define EDU_BUF_SIZE	4096
#define EDU_STATUS_IRQFACT	0x80
#define EDU_DMA_START		0x01
#define EDU_DMA_TO_RAM		0x02
#define EDU_DMA_IRQ		0x04
#define EDU_IRQ_DMA_DONE	0x100

static bool gfp_dma = true;
module_param(gfp_dma, bool, 0444);
MODULE_PARM_DESC(gfp_dma, "allocate streaming buffers in ZONE_DMA (below 16 MiB)");

struct edu {
	struct pci_dev *pdev;
	void __iomem *mmio;
	int irq;
	struct mutex lock;		/* one operation at a time */
	struct completion done;		/* completed by the threaded handler */
	u32 irq_status;			/* written by the hard handler */
	ktime_t t_hard;
	atomic_t nhard, nthread;
};

/* ---- interrupt handlers -------------------------------------------------- */
static irqreturn_t edu_hardirq(int irq, void *data)
{
	struct edu *edu = data;
	u32 st = ioread32(edu->mmio + EDU_IRQ_STATUS);

	if (!st)
		return IRQ_NONE;		/* not ours (shared INTx) */
	iowrite32(st, edu->mmio + EDU_IRQ_ACK);	/* ack, or INTx stays high */
	edu->irq_status = st;
	edu->t_hard = ktime_get();
	atomic_inc(&edu->nhard);
	return IRQ_WAKE_THREAD;
}

static irqreturn_t edu_thread(int irq, void *data)
{
	struct edu *edu = data;

	atomic_inc(&edu->nthread);
	complete(&edu->done);
	return IRQ_HANDLED;
}

static int edu_wait(struct edu *edu, const char *what)
{
	if (!wait_for_completion_timeout(&edu->done, msecs_to_jiffies(2000))) {
		dev_err(&edu->pdev->dev, "timeout waiting for %s\n", what);
		return -ETIMEDOUT;
	}
	return 0;
}

/* raise one interrupt by software; return hard and thread latencies */
static int edu_raise(struct edu *edu, u32 val, s64 *hard_ns, s64 *thread_ns)
{
	ktime_t t0;
	int ret;

	reinit_completion(&edu->done);
	t0 = ktime_get();
	iowrite32(val, edu->mmio + EDU_IRQ_RAISE);
	ret = edu_wait(edu, "raised irq");
	if (!ret) {
		*hard_ns = ktime_to_ns(ktime_sub(edu->t_hard, t0));
		*thread_ns = ktime_to_ns(ktime_sub(ktime_get(), t0));
	}
	return ret;
}

static int edu_dma(struct edu *edu, dma_addr_t ram, bool to_ram, u32 len)
{
	reinit_completion(&edu->done);
	writeq(to_ram ? EDU_BUF : ram, edu->mmio + EDU_DMA_SRC);
	writeq(to_ram ? ram : EDU_BUF, edu->mmio + EDU_DMA_DST);
	writeq(len, edu->mmio + EDU_DMA_COUNT);
	/* the writes above are posted, in order, before the "start" write */
	writeq(EDU_DMA_START | EDU_DMA_IRQ | (to_ram ? EDU_DMA_TO_RAM : 0),
	       edu->mmio + EDU_DMA_CMD);
	return edu_wait(edu, "DMA");
}

/* ---- self-test, run at probe -------------------------------------------- */
static void edu_irq_test(struct edu *edu, int n)
{
	s64 h, t, hmin = S64_MAX, hmax = 0, hsum = 0, tsum = 0;
	int i;

	for (i = 0; i < n; i++) {
		if (edu_raise(edu, 0x1, &h, &t))
			return;
		hmin = min(hmin, h);
		hmax = max(hmax, h);
		hsum += h;
		tsum += t;
	}
	dev_info(&edu->pdev->dev,
		 "%d raised irqs: write->hardirq min %lld avg %lld max %lld ns, "
		 "write->thread done avg %lld ns\n",
		 n, hmin, hsum / n, hmax, tsum / n);
}

static void edu_fact_test(struct edu *edu, u32 n)
{
	reinit_completion(&edu->done);
	iowrite32(EDU_STATUS_IRQFACT, edu->mmio + EDU_STATUS);
	iowrite32(n, edu->mmio + EDU_FACT);
	if (!edu_wait(edu, "factorial"))
		dev_info(&edu->pdev->dev, "factorial(%u) = %u (irq status %#x)\n",
			 n, ioread32(edu->mmio + EDU_FACT), edu->irq_status);
}

static void edu_coherent_test(struct edu *edu)
{
	struct device *dev = &edu->pdev->dev;
	dma_addr_t handle;
	u8 *buf;
	int i, bad = 0;

	/* one buffer, always coherent: no sync calls needed */
	buf = dma_alloc_coherent(dev, EDU_BUF_SIZE, &handle, GFP_KERNEL);
	if (!buf)
		return;
	for (i = 0; i < EDU_BUF_SIZE; i++)
		buf[i] = i ^ 0x5a;
	if (edu_dma(edu, handle, false, EDU_BUF_SIZE))
		goto out;
	memset(buf, 0, EDU_BUF_SIZE);
	if (edu_dma(edu, handle, true, EDU_BUF_SIZE))
		goto out;
	for (i = 0; i < EDU_BUF_SIZE; i++)
		bad += buf[i] != (u8)(i ^ 0x5a);
	dev_info(dev, "coherent DMA: cpu %px phys %pa dma %pad, round trip %s\n",
		 buf, &(phys_addr_t){ virt_to_phys(buf) }, &handle,
		 bad ? "CORRUPTED" : "ok");
out:
	dma_free_coherent(dev, EDU_BUF_SIZE, buf, handle);
}

static void edu_streaming_test(struct edu *edu)
{
	struct device *dev = &edu->pdev->dev;
	phys_addr_t phys;
	dma_addr_t h;
	u8 *out, *in;
	int i, bad = 0;

	/*
	 * Streaming DMA maps memory the driver already has. With a 28-bit
	 * device on x86 without an IOMMU and with swiotlb disabled (less than
	 * 4 GiB of RAM), ordinary kmalloc() memory may be out of reach:
	 * gfp_dma=0 shows the resulting mapping failure.
	 */
	gfp_t gfp = GFP_KERNEL | (gfp_dma ? GFP_DMA : 0);

	out = kmalloc(EDU_BUF_SIZE, gfp);
	in = kzalloc(EDU_BUF_SIZE, gfp);
	if (!out || !in)
		goto free;
	for (i = 0; i < EDU_BUF_SIZE; i++)
		out[i] = 255 - (i & 0xff);

	phys = virt_to_phys(out);
	h = dma_map_single(dev, out, EDU_BUF_SIZE, DMA_TO_DEVICE);
	if (dma_mapping_error(dev, h)) {
		dev_err(dev, "streaming DMA: cannot map phys %pa\n", &phys);
		goto free;
	}
	dev_info(dev, "streaming DMA: phys %pa mapped to dma %pad%s\n", &phys, &h,
		 phys == h ? "" : " (bounced through swiotlb)");
	edu_dma(edu, h, false, EDU_BUF_SIZE);
	dma_unmap_single(dev, h, EDU_BUF_SIZE, DMA_TO_DEVICE);

	h = dma_map_single(dev, in, EDU_BUF_SIZE, DMA_FROM_DEVICE);
	if (dma_mapping_error(dev, h))
		goto free;
	edu_dma(edu, h, true, EDU_BUF_SIZE);
	/* the CPU may only look at the buffer after unmap (or sync_for_cpu) */
	dma_unmap_single(dev, h, EDU_BUF_SIZE, DMA_FROM_DEVICE);
	for (i = 0; i < EDU_BUF_SIZE; i++)
		bad += in[i] != out[i];
	dev_info(dev, "streaming DMA: round trip %s\n", bad ? "CORRUPTED" : "ok");
free:
	kfree(out);
	kfree(in);
}

/* ---- sysfs: raise N interrupts on demand -------------------------------- */
static ssize_t raise_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct edu *edu = dev_get_drvdata(dev);
	unsigned int n, i;
	s64 h, t;
	int ret = kstrtouint(buf, 0, &n);

	if (ret)
		return ret;
	guard(mutex)(&edu->lock);
	for (i = 0; i < n; i++) {
		ret = edu_raise(edu, 0x2, &h, &t);
		if (ret)
			return ret;
	}
	return count;
}
static DEVICE_ATTR_WO(raise);

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct edu *edu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "irq %d hard %d thread %d\n", edu->irq,
			  atomic_read(&edu->nhard), atomic_read(&edu->nthread));
}
static DEVICE_ATTR_RO(stats);

static struct attribute *edu_attrs[] = {
	&dev_attr_raise.attr,
	&dev_attr_stats.attr,
	NULL,
};
ATTRIBUTE_GROUPS(edu);

/* ---- probe -------------------------------------------------------------- */
static int edu_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct edu *edu;
	u32 ident, live;
	int ret;

	edu = devm_kzalloc(dev, sizeof(*edu), GFP_KERNEL);
	if (!edu)
		return -ENOMEM;
	edu->pdev = pdev;
	mutex_init(&edu->lock);
	init_completion(&edu->done);
	pci_set_drvdata(pdev, edu);

	ret = pcim_enable_device(pdev);
	if (ret)
		return ret;
	edu->mmio = pcim_iomap_region(pdev, 0, "edu_svc");	/* request + map */
	if (IS_ERR(edu->mmio))
		return PTR_ERR(edu->mmio);
	/* the device only drives 28 address bits */
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(28));
	if (ret)
		return ret;
	pci_set_master(pdev);		/* allow the device to master the bus */

	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI | PCI_IRQ_INTX);
	if (ret < 0)
		return ret;
	edu->irq = pci_irq_vector(pdev, 0);
	ret = devm_request_threaded_irq(dev, edu->irq, edu_hardirq, edu_thread,
					IRQF_SHARED | IRQF_ONESHOT, "edu_svc", edu);
	if (ret)
		return ret;

	ident = ioread32(edu->mmio + EDU_IDENT);
	iowrite32(0x12345678, edu->mmio + EDU_LIVENESS);
	live = ioread32(edu->mmio + EDU_LIVENESS);
	dev_info(dev, "ident %#010x (v%u.%u), liveness %#010x, irq %d (%s)\n",
		 ident, ident >> 24, (ident >> 16) & 0xff, live, edu->irq,
		 pdev->msi_enabled ? "MSI" : "INTx");

	guard(mutex)(&edu->lock);
	edu_irq_test(edu, 1000);
	edu_fact_test(edu, 12);
	edu_coherent_test(edu);
	edu_streaming_test(edu);
	return 0;
}

static void edu_remove(struct pci_dev *pdev)
{
	struct edu *edu = pci_get_drvdata(pdev);

	dev_info(&pdev->dev, "remove: %d hard / %d threaded interrupts\n",
		 atomic_read(&edu->nhard), atomic_read(&edu->nthread));
	/* devres frees the IRQ, then the vectors, the mapping and the region */
}

static const struct pci_device_id edu_ids[] = {
	{ PCI_DEVICE(0x1234, 0x11e8) },
	{ }
};
MODULE_DEVICE_TABLE(pci, edu_ids);

static struct pci_driver edu_driver = {
	.name = "edu_svc",
	.id_table = edu_ids,
	.probe = edu_probe,
	.remove = edu_remove,
	.dev_groups = edu_groups,	/* copied into driver.dev_groups */
};
module_pci_driver(edu_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("IRQ, completion and DMA services on QEMU's edu device");
