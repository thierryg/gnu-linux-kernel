// SPDX-License-Identifier: GPL-2.0
/*
 * kramdisk.c - a blk-mq RAM disk for kernel 7.3 (/dev/kramdisk0, partitionable).
 *
 * It replaces the 2.6 "sbull" of KDT2010 slides 212-214: no request_fn, no
 * blk_init_queue(), no make_request: the block layer hands us struct request
 * objects through blk_mq_ops.queue_rq(), one software queue per CPU feeding
 * nr_hw_queues hardware contexts. Queue limits are given atomically at
 * allocation time (struct queue_limits, 6.9+), features included (6.11+).
 *
 * Data lives in one vmalloc()ed area (brd uses an xarray of pages instead).
 */
#include <linux/module.h>
#include <linux/blkdev.h>
#include <linux/blk-mq.h>
#include <linux/hdreg.h>
#include <linux/vmalloc.h>
#include <linux/highmem.h>

static unsigned int size_mb = 16;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "disk size in MiB");

static unsigned int hw_queues = 2;
module_param(hw_queues, uint, 0444);
MODULE_PARM_DESC(hw_queues, "number of hardware queues");

#define KRD_MINORS 16			/* whole disk + 15 partitions */

struct krd {
	int major;
	u8 *data;
	sector_t sectors;		/* capacity in 512-byte sectors */
	struct blk_mq_tag_set tag_set;
	struct gendisk *disk;
};

static struct krd krd;

/*
 * Runs in the submitter's context (or kblockd); may not sleep unless the tag
 * set has BLK_MQ_F_BLOCKING. Each segment is a (page, offset, len) bio_vec.
 */
static blk_status_t krd_queue_rq(struct blk_mq_hw_ctx *hctx,
				 const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct krd *d = hctx->queue->queuedata;
	loff_t pos = (loff_t)blk_rq_pos(rq) << SECTOR_SHIFT;
	struct req_iterator iter;
	struct bio_vec bvec;
	blk_status_t st = BLK_STS_OK;

	blk_mq_start_request(rq);	/* starts the timeout clock, accounting */

	if (blk_rq_pos(rq) + blk_rq_sectors(rq) > d->sectors) {
		st = BLK_STS_IOERR;
		goto out;
	}

	switch (req_op(rq)) {
	case REQ_OP_READ:
		rq_for_each_segment(bvec, rq, iter) {
			memcpy_to_bvec(&bvec, d->data + pos);
			pos += bvec.bv_len;
		}
		break;
	case REQ_OP_WRITE:
		rq_for_each_segment(bvec, rq, iter) {
			memcpy_from_bvec(d->data + pos, &bvec);
			pos += bvec.bv_len;
		}
		break;
	case REQ_OP_DISCARD:
	case REQ_OP_WRITE_ZEROES:
		memset(d->data + pos, 0, blk_rq_bytes(rq));
		break;
	case REQ_OP_FLUSH:		/* RAM is always "stable" */
		break;
	default:
		st = BLK_STS_NOTSUPP;
	}
out:
	blk_mq_end_request(rq, st);	/* completes all bios of the request */
	return BLK_STS_OK;		/* "accepted": the result is in st */
}

static const struct blk_mq_ops krd_mq_ops = {
	.queue_rq = krd_queue_rq,
};

/* HDIO_GETGEO: a fake CHS geometry for old partitioning tools. */
static int krd_getgeo(struct gendisk *disk, struct hd_geometry *geo)
{
	geo->heads = 4;
	geo->sectors = 16;
	geo->cylinders = get_capacity(disk) / (4 * 16);
	geo->start = 0;
	return 0;
}

static const struct block_device_operations krd_fops = {
	.owner	= THIS_MODULE,
	.getgeo	= krd_getgeo,
};

static int __init krd_init(void)
{
	struct queue_limits lim = {
		.logical_block_size	= 512,
		.physical_block_size	= 4096,
		.max_hw_sectors		= 1024,		/* 512 KiB per request */
		.max_hw_discard_sectors	= UINT_MAX,
		.max_write_zeroes_sectors = UINT_MAX,
		.discard_granularity	= 4096,
		/* No BLK_FEAT_ROTATIONAL: an SSD-like, non-rotational disk.
		 * BLK_FEAT_IO_STAT: account I/O in /sys/block/X/stat. */
		.features		= BLK_FEAT_IO_STAT,
	};
	int err;

	if (!size_mb || !hw_queues)
		return -EINVAL;
	krd.sectors = (sector_t)size_mb << (20 - SECTOR_SHIFT);
	krd.data = vzalloc((size_t)size_mb << 20);
	if (!krd.data)
		return -ENOMEM;

	/* Optional since 2.6.25 (dynamic devt), kept to show /proc/devices. */
	krd.major = register_blkdev(0, "kramdisk");
	if (krd.major < 0) {
		err = krd.major;
		goto out_free;
	}

	krd.tag_set.ops = &krd_mq_ops;
	krd.tag_set.nr_hw_queues = hw_queues;
	krd.tag_set.queue_depth = 64;
	krd.tag_set.numa_node = NUMA_NO_NODE;
	krd.tag_set.cmd_size = 0;	/* no per-request driver data */
	err = blk_mq_alloc_tag_set(&krd.tag_set);
	if (err)
		goto out_unregister;

	/* gendisk + request_queue in one call; lim is validated here. */
	krd.disk = blk_mq_alloc_disk(&krd.tag_set, &lim, &krd);
	if (IS_ERR(krd.disk)) {
		err = PTR_ERR(krd.disk);
		goto out_tags;
	}
	krd.disk->major = krd.major;
	krd.disk->first_minor = 0;
	krd.disk->minors = KRD_MINORS;
	krd.disk->fops = &krd_fops;
	krd.disk->private_data = &krd;
	snprintf(krd.disk->disk_name, DISK_NAME_LEN, "kramdisk0");
	set_capacity(krd.disk, krd.sectors);

	/* The disk is live after this: partitions are scanned, uevent sent. */
	err = add_disk(krd.disk);
	if (err)
		goto out_disk;
	pr_info("kramdisk: %u MiB, major %d, %u hw queues\n",
		size_mb, krd.major, hw_queues);
	return 0;

out_disk:
	put_disk(krd.disk);
out_tags:
	blk_mq_free_tag_set(&krd.tag_set);
out_unregister:
	unregister_blkdev(krd.major, "kramdisk");
out_free:
	vfree(krd.data);
	return err;
}

static void __exit krd_exit(void)
{
	del_gendisk(krd.disk);		/* drains I/O, removes partitions */
	put_disk(krd.disk);		/* last ref frees disk and queue */
	blk_mq_free_tag_set(&krd.tag_set);
	unregister_blkdev(krd.major, "kramdisk");
	vfree(krd.data);
}

module_init(krd_init);
module_exit(krd_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("blk-mq RAM disk");
