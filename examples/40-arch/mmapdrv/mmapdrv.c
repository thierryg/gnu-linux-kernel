// SPDX-License-Identifier: GPL-2.0
/*
 * mmapdrv.c - three ways for a driver to implement mmap() (Part IV).
 *
 *   /dev/mmap_remap    f_op->mmap + remap_pfn_range(): the whole range is
 *                      mapped at mmap() time (successor of 2.4's
 *                      remap_page_range()); VMA gets VM_IO | VM_PFNMAP.
 *   /dev/mmap_fault    f_op->mmap installs vm_ops->fault: pages are mapped
 *                      one by one on first touch (vmalloc_user() buffer).
 *   /dev/mmap_prepare  f_op->mmap_prepare (6.16+) + mmap_action_map_kernel_
 *                      pages_full(): the core maps the pages after the VMA
 *                      is set up (the API meant to replace ->mmap).
 *
 * Each device owns a 4-page buffer, readable with read() so that user space
 * can check that its stores through the mapping reached kernel memory.
 */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/gfp.h>
#include <linux/vmalloc.h>
#include <linux/atomic.h>

#define NPAGES	4
#define BUFSZ	(NPAGES * PAGE_SIZE)

struct mdev {
	struct miscdevice misc;
	struct page *pages[NPAGES];
	void *vbuf;		/* contiguous kernel view of the buffer */
	atomic_t faults;
};

static struct mdev *to_mdev(struct file *file)
{
	struct miscdevice *misc = file->private_data;	/* set by misc_open */

	return container_of(misc, struct mdev, misc);
}

static ssize_t mdev_read(struct file *file, char __user *ubuf, size_t count,
			 loff_t *ppos)
{
	return simple_read_from_buffer(ubuf, count, ppos, to_mdev(file)->vbuf,
				       BUFSZ);
}

/* Common checks: the mapping must fit inside the NPAGES buffer. */
static bool range_ok(unsigned long pgoff, unsigned long npages)
{
	return pgoff < NPAGES && npages <= NPAGES - pgoff;
}

/* ---- 1. remap_pfn_range() ------------------------------------------- */
static struct mdev remap_dev;

static int remap_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long size = vma->vm_end - vma->vm_start;
	unsigned long pfn = page_to_pfn(remap_dev.pages[0]) + vma->vm_pgoff;

	if (!range_ok(vma->vm_pgoff, size >> PAGE_SHIFT))
		return -EINVAL;
	pr_info("mmapdrv: remap_pfn_range(%#lx, pfn %#lx, %lu bytes)\n",
		vma->vm_start, pfn, size);
	return remap_pfn_range(vma, vma->vm_start, pfn, size,
			       vma->vm_page_prot);
}

static const struct file_operations remap_fops = {
	.owner	= THIS_MODULE,
	.read	= mdev_read,
	.mmap	= remap_mmap,
	.llseek	= default_llseek,
};

/* ---- 2. vm_operations_struct.fault --------------------------------- */
static struct mdev fault_dev;

static vm_fault_t fault_fault(struct vm_fault *vmf)
{
	struct page *page;

	if (vmf->pgoff >= NPAGES)
		return VM_FAULT_SIGBUS;
	page = vmalloc_to_page(fault_dev.vbuf + (vmf->pgoff << PAGE_SHIFT));
	get_page(page);		/* reference handed over to the page table */
	vmf->page = page;
	atomic_inc(&fault_dev.faults);
	pr_info("mmapdrv: fault at %#lx (pgoff %lu) -> pfn %#lx\n",
		vmf->address, vmf->pgoff, page_to_pfn(page));
	return 0;
}

static const struct vm_operations_struct fault_vm_ops = {
	.fault = fault_fault,
};

static int fault_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long size = vma->vm_end - vma->vm_start;

	if (!range_ok(vma->vm_pgoff, size >> PAGE_SHIFT))
		return -EINVAL;
	vma->vm_ops = &fault_vm_ops;
	vm_flags_set(vma, VM_DONTEXPAND | VM_DONTDUMP);
	pr_info("mmapdrv: fault-based mmap of %lu bytes, nothing mapped yet\n",
		size);
	return 0;
}

static const struct file_operations fault_fops = {
	.owner	= THIS_MODULE,
	.read	= mdev_read,
	.mmap	= fault_mmap,
	.llseek	= default_llseek,
};

/* ---- 3. mmap_prepare + mmap_action ---------------------------------- */
static struct mdev prep_dev;

static int prep_mmap_prepare(struct vm_area_desc *desc)
{
	if (desc->pgoff || vma_desc_pages(desc) > NPAGES)
		return -EINVAL;
	pr_info("mmapdrv: mmap_prepare [%#lx-%#lx), core will insert %lu pages\n",
		desc->start, desc->end, vma_desc_pages(desc));
	mmap_action_map_kernel_pages_full(desc, prep_dev.pages);
	return 0;
}

static const struct file_operations prep_fops = {
	.owner		= THIS_MODULE,
	.read		= mdev_read,
	.mmap_prepare	= prep_mmap_prepare,
	.llseek		= default_llseek,
};

/* ---- setup ---------------------------------------------------------- */
static void fill(struct mdev *d)
{
	int i;

	for (i = 0; i < NPAGES; i++)
		snprintf(d->vbuf + i * PAGE_SIZE, 64, "%s: page %d, pfn %#lx",
			 d->misc.name, i, page_to_pfn(d->pages[i]));
}

static int remap_alloc(void)
{
	/* order-2 block, split so every page has its own refcount */
	struct page *page = alloc_pages(GFP_KERNEL | __GFP_ZERO, 2);
	int i;

	if (!page)
		return -ENOMEM;
	split_page(page, 2);
	for (i = 0; i < NPAGES; i++)
		remap_dev.pages[i] = page + i;
	remap_dev.vbuf = page_address(page);	/* contiguous in linear map */
	return 0;
}

static int fault_alloc(void)
{
	int i;

	fault_dev.vbuf = vmalloc_user(BUFSZ);	/* zeroed, VM_USERMAP */
	if (!fault_dev.vbuf)
		return -ENOMEM;
	for (i = 0; i < NPAGES; i++)
		fault_dev.pages[i] = vmalloc_to_page(fault_dev.vbuf + i * PAGE_SIZE);
	return 0;
}

static int prep_alloc(void)
{
	int i;

	for (i = 0; i < NPAGES; i++) {
		prep_dev.pages[i] = alloc_page(GFP_KERNEL | __GFP_ZERO);
		if (!prep_dev.pages[i])
			return -ENOMEM;
	}
	/* scattered pages, glued together in vmalloc space */
	prep_dev.vbuf = vmap(prep_dev.pages, NPAGES, VM_MAP, PAGE_KERNEL);
	return prep_dev.vbuf ? 0 : -ENOMEM;
}

static void free_all(void)
{
	int i;

	if (prep_dev.vbuf)
		vunmap(prep_dev.vbuf);
	for (i = 0; i < NPAGES; i++) {
		if (prep_dev.pages[i])
			__free_page(prep_dev.pages[i]);
		if (remap_dev.pages[i])
			__free_page(remap_dev.pages[i]);
	}
	vfree(fault_dev.vbuf);
}

static struct mdev *const devs[] = { &remap_dev, &fault_dev, &prep_dev };

static int __init mmapdrv_init(void)
{
	int i, ret;

	remap_dev.misc = (struct miscdevice){ .minor = MISC_DYNAMIC_MINOR,
		.name = "mmap_remap", .fops = &remap_fops, .mode = 0666 };
	fault_dev.misc = (struct miscdevice){ .minor = MISC_DYNAMIC_MINOR,
		.name = "mmap_fault", .fops = &fault_fops, .mode = 0666 };
	prep_dev.misc = (struct miscdevice){ .minor = MISC_DYNAMIC_MINOR,
		.name = "mmap_prepare", .fops = &prep_fops, .mode = 0666 };

	ret = remap_alloc();
	if (!ret)
		ret = fault_alloc();
	if (!ret)
		ret = prep_alloc();
	if (ret)
		goto err_free;
	for (i = 0; i < ARRAY_SIZE(devs); i++) {
		fill(devs[i]);
		ret = misc_register(&devs[i]->misc);
		if (ret)
			goto err_dereg;
	}
	pr_info("mmapdrv: 3 devices, %lu bytes each\n", BUFSZ);
	return 0;

err_dereg:
	while (--i >= 0)
		misc_deregister(&devs[i]->misc);
err_free:
	free_all();
	return ret;
}

static void __exit mmapdrv_exit(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(devs); i++)
		misc_deregister(&devs[i]->misc);
	pr_info("mmapdrv: %d faults served by /dev/mmap_fault\n",
		atomic_read(&fault_dev.faults));
	free_all();
}

module_init(mmapdrv_init);
module_exit(mmapdrv_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("mmap demo: remap_pfn_range, fault handler, mmap_prepare");
