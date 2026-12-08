// SPDX-License-Identifier: GPL-2.0
/*
 * memalloc.c - tour of the kernel memory allocators (Part IV, memory).
 *
 * Prints REAL addresses (%px, on purpose: this is a lab), sizes, zones and
 * page frame numbers for: kmalloc size classes, kmalloc_obj(), the page
 * allocator (__get_free_pages, alloc_pages, folio_alloc), vmalloc,
 * kvmalloc, a private slab cache, GFP_ATOMIC, the scoped NOIO API and
 * devm_ (managed) allocations. The slab cache stays alive while the module
 * is loaded so that /sys/kernel/slab/memalloc_obj can be inspected.
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/mmzone.h>
#include <linux/vmalloc.h>
#include <linux/sched/mm.h>
#include <linux/spinlock.h>
#include <linux/device.h>
#include <linux/device/faux.h>
#include <linux/io.h>
#include <asm/pgtable.h>

struct memalloc_obj {
	u64 id;
	char name[40];
};

static struct kmem_cache *obj_cache;
static struct memalloc_obj *objs[3];
static DEFINE_SPINLOCK(demo_lock);

/* Where does a linear-map (kmalloc/page) address live physically? */
static void show_linear(const char *what, void *p)
{
	struct page *page = virt_to_page(p);
	phys_addr_t phys = virt_to_phys(p);

	pr_info("  %-22s virt=%px phys=%pa pfn=%#lx zone=%s\n", what, p,
		&phys, page_to_pfn(page), page_zone(page)->name);
}

static void layout(void)
{
	pr_info("== x86-64 kernel virtual layout (this boot, KASLR) ==\n");
	pr_info("  paging levels          : %d (la57 %s)\n",
		pgtable_l5_enabled() ? 5 : 4,
		pgtable_l5_enabled() ? "on" : "off: P4D folded");
	pr_info("  PAGE_SIZE=%lu PAGE_SHIFT=%d PTRS_PER_PTE=%d PTRS_PER_PMD=%d\n",
		PAGE_SIZE, PAGE_SHIFT, PTRS_PER_PTE, PTRS_PER_PMD);
	pr_info("  PAGE_OFFSET  (direct map) = %px\n", (void *)PAGE_OFFSET);
	pr_info("  VMALLOC_START             = %px\n", (void *)VMALLOC_START);
	pr_info("  VMEMMAP_START (struct page[]) = %px\n", (void *)VMEMMAP_START);
	pr_info("  __START_KERNEL_map        = %px\n", (void *)__START_KERNEL_map);
	pr_info("  MODULES_VADDR             = %px\n", (void *)MODULES_VADDR);
	pr_info("  this function (module text)= %px\n", (void *)layout);
}

static void kmalloc_classes(void)
{
	static const size_t sizes[] = { 1, 8, 24, 100, 192, 193, 1000, 1024,
					1025, 3000, 5000, 8192, 9000, 100000 };
	unsigned int i;

	pr_info("== kmalloc(): requested size -> ksize() (size class) ==\n");
	for (i = 0; i < ARRAY_SIZE(sizes); i++) {
		void *p = kmalloc(sizes[i], GFP_KERNEL);

		if (!p)
			continue;
		pr_info("  kmalloc(%6zu) -> ksize %6zu at %px%s\n", sizes[i],
			ksize(p), p,
			sizes[i] > KMALLOC_MAX_CACHE_SIZE ? " (page allocator)" : "");
		kfree(p);
	}
	pr_info("  KMALLOC_MAX_CACHE_SIZE=%lu KMALLOC_MAX_SIZE=%lu\n",
		(unsigned long)KMALLOC_MAX_CACHE_SIZE,
		(unsigned long)KMALLOC_MAX_SIZE);
	{
		void *p = kmalloc(KMALLOC_MAX_SIZE * 2, GFP_KERNEL | __GFP_NOWARN);

		pr_info("  kmalloc(%lu, __GFP_NOWARN) -> %px (too big)\n",
			(unsigned long)KMALLOC_MAX_SIZE * 2, p);
		kfree(p);
	}
}

static void typed_and_zones(void)
{
	struct memalloc_obj *o = kzalloc_obj(*o);	/* 7.0+: size from the type */
	void *dma = kmalloc(64, GFP_KERNEL | GFP_DMA);
	unsigned long flags;
	void *atomic;

	pr_info("== kzalloc_obj(), GFP_DMA, GFP_ATOMIC ==\n");
	if (o) {
		pr_info("  kzalloc_obj(struct memalloc_obj): %zu bytes, ksize %zu\n",
			sizeof(*o), ksize(o));
		show_linear("kzalloc_obj", o);
	}
	if (dma)
		show_linear("kmalloc GFP_DMA", dma);
	spin_lock_irqsave(&demo_lock, flags);
	atomic = kmalloc(128, GFP_ATOMIC);	/* must not sleep here */
	spin_unlock_irqrestore(&demo_lock, flags);
	if (atomic)
		show_linear("kmalloc GFP_ATOMIC", atomic);
	kfree(atomic);
	kfree(dma);
	kfree(o);
}

static void page_allocator(void)
{
	unsigned long addr = __get_free_pages(GFP_KERNEL, 2);
	unsigned long zp = get_zeroed_page(GFP_KERNEL);
	struct page *pg = alloc_pages(GFP_KERNEL | GFP_DMA32, 3);
	struct folio *folio = folio_alloc(GFP_KERNEL, 2);

	pr_info("== page allocator (buddy) ==\n");
	if (addr) {
		show_linear("__get_free_pages(o=2)", (void *)addr);
		free_pages(addr, 2);
	}
	if (zp) {
		pr_info("  get_zeroed_page: first byte %d\n", *(u8 *)zp);
		free_page(zp);
	}
	if (pg) {
		show_linear("alloc_pages(DMA32,o=3)", page_address(pg));
		__free_pages(pg, 3);
	}
	if (folio) {
		pr_info("  folio_alloc(o=2): order %u, %zu bytes, %ld pages\n",
			folio_order(folio), folio_size(folio),
			folio_nr_pages(folio));
		show_linear("folio_address", folio_address(folio));
		folio_put(folio);
	}
}

static void virtual_allocators(void)
{
	void *v = vmalloc(1 << 20);
	void *small = kvmalloc(4096, GFP_KERNEL);
	void *big = kvmalloc(8 << 20, GFP_KERNEL);
	int i;

	pr_info("== vmalloc / kvmalloc ==\n");
	if (v) {
		pr_info("  vmalloc(1 MiB) = %px is_vmalloc_addr=%d\n", v,
			is_vmalloc_addr(v));
		for (i = 0; i < 4; i++)
			pr_info("    page %d -> pfn %#lx\n", i,
				page_to_pfn(vmalloc_to_page(v + i * PAGE_SIZE)));
		vfree(v);
	}
	if (small)
		pr_info("  kvmalloc(4 KiB) = %px is_vmalloc_addr=%d (kmalloc)\n",
			small, is_vmalloc_addr(small));
	if (big)
		pr_info("  kvmalloc(8 MiB) = %px is_vmalloc_addr=%d (vmalloc fallback)\n",
			big, is_vmalloc_addr(big));
	kvfree(big);
	kvfree(small);
}

static void scoped_noio(void)
{
	gfp_t before = current_gfp_context(GFP_KERNEL), after;
	unsigned int noio = memalloc_noio_save();

	after = current_gfp_context(GFP_KERNEL);
	memalloc_noio_restore(noio);
	pr_info("== scoped API: memalloc_noio_save() ==\n");
	pr_info("  GFP_KERNEL outside scope: %pGg\n", &before);
	pr_info("  GFP_KERNEL inside  scope: %pGg\n", &after);
}

static int create_cache(void)
{
	int i;

	obj_cache = KMEM_CACHE(memalloc_obj, SLAB_HWCACHE_ALIGN);
	if (!obj_cache)
		return -ENOMEM;
	pr_info("== kmem_cache \"memalloc_obj\": object %zu bytes ==\n",
		sizeof(struct memalloc_obj));
	for (i = 0; i < ARRAY_SIZE(objs); i++) {
		objs[i] = kmem_cache_zalloc(obj_cache, GFP_KERNEL);
		if (!objs[i])
			return -ENOMEM;
		objs[i]->id = i;
		pr_info("  obj %d at %px (stride %td)\n", i, objs[i],
			i ? (char *)objs[i] - (char *)objs[i - 1] : 0);
	}
	return 0;
}

static void devm_demo(void)
{
	struct faux_device *fdev = faux_device_create("memalloc-demo", NULL, NULL);
	void *p;

	if (!fdev)
		return;
	p = devm_kzalloc(&fdev->dev, 512, GFP_KERNEL);
	pr_info("== devm_kzalloc on faux device %s: %px (freed with the device) ==\n",
		dev_name(&fdev->dev), p);
	faux_device_destroy(fdev);	/* releases every devm_ resource */
}

static void destroy_cache(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(objs); i++)
		if (objs[i])
			kmem_cache_free(obj_cache, objs[i]);
	kmem_cache_destroy(obj_cache);
}

static int __init memalloc_init(void)
{
	int ret;

	layout();
	kmalloc_classes();
	typed_and_zones();
	page_allocator();
	virtual_allocators();
	scoped_noio();
	devm_demo();
	ret = create_cache();
	if (ret)
		destroy_cache();
	return ret;
}

static void __exit memalloc_exit(void)
{
	destroy_cache();
	pr_info("memalloc: cache destroyed, unloaded\n");
}

module_init(memalloc_init);
module_exit(memalloc_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Thierry GAYET");
MODULE_DESCRIPTION("Kernel memory allocators demo");
