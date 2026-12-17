// SPDX-License-Identifier: GPL-2.0-only
/*
 * SC-51A x1q-ion: a minimal /dev/ion for the stock Android NPU user space (libnpu.so) running in an Android chroot
 * on mainline Linux (Claude, 2026-12-05, docs/accel-bringup.md §npu). Mainline has no ION; this implements only what
 * libnpu uses (seen with tools/accel/npusim under qemu, 2026-12-05):
 *   ION_IOC_ALLOC (_IOWR('I', 0, struct ion_allocation_data))  -> a dma-buf fd backed by system pages (heap id 25)
 *   ION_IOC_HEAP_QUERY (_IOWR('I', 8, ...))                     -> one heap: "system", id 25
 *   anything else (libion's legacy probe ioctl nr 1)            -> -ENOTTY, so libion uses the new ABI
 * The dma-buf supports mmap, DMA_BUF_IOCTL_SYNC (begin/end_cpu_access) and attach/map for a device (the NPU maps it
 * through its SMMU). ABI: Samsung SM8250 kernel drivers/staging/android/uapi/ion.h (Linux 4.19 "new" ION).
 */
#include <linux/dma-buf.h>
#include <linux/dma-map-ops.h>
#include <linux/dma-mapping.h>
#include <linux/highmem.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mm.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

struct ion_allocation_data { __u64 len; __u32 heap_id_mask; __u32 flags; __u32 fd; __u32 unused; };
struct ion_heap_data { char name[32]; __u32 type; __u32 heap_id; __u32 reserved0, reserved1, reserved2; };
struct ion_heap_query { __u32 cnt; __u32 reserved0; __u64 heaps; __u32 reserved1, reserved2; };
#define ION_IOC_ALLOC		_IOWR('I', 0, struct ion_allocation_data)
#define ION_IOC_HEAP_QUERY	_IOWR('I', 8, struct ion_heap_query)
#define ION_SYSTEM_HEAP_ID	25
#define ION_MAX_ALLOC		(256UL << 20)

static unsigned long alloc_total;
module_param(alloc_total, ulong, 0444);
MODULE_PARM_DESC(alloc_total, "bytes currently allocated (read-only)");

struct xbuf {
	size_t size; pgoff_t npages; struct page **pages; struct sg_table sgt;	/* CPU-side table (for vmap/mmap) */
	struct mutex lock; struct list_head attachments; void *vaddr; int vmap_cnt;
};
struct xattach { struct device *dev; struct sg_table sgt; struct list_head list; bool mapped; };

static int xb_attach(struct dma_buf *d, struct dma_buf_attachment *a)
{
	struct xbuf *b = d->priv; struct xattach *x = kzalloc(sizeof(*x), GFP_KERNEL); int ret;
	if (!x) return -ENOMEM;
	ret = sg_alloc_table_from_pages(&x->sgt, b->pages, b->npages, 0, b->size, GFP_KERNEL);
	if (ret) { kfree(x); return ret; }
	x->dev = a->dev; a->priv = x; INIT_LIST_HEAD(&x->list);
	mutex_lock(&b->lock); list_add(&x->list, &b->attachments); mutex_unlock(&b->lock);
	return 0;
}
static void xb_detach(struct dma_buf *d, struct dma_buf_attachment *a)
{
	struct xbuf *b = d->priv; struct xattach *x = a->priv;
	mutex_lock(&b->lock); list_del(&x->list); mutex_unlock(&b->lock);
	sg_free_table(&x->sgt); kfree(x);
}
static struct sg_table *xb_map(struct dma_buf_attachment *a, enum dma_data_direction dir)
{
	struct xattach *x = a->priv; int ret = dma_map_sgtable(a->dev, &x->sgt, dir, 0);
	if (ret) return ERR_PTR(ret);
	/*
	 * Mapping only writes the CPU cache back; the lines (the zeros from the allocation) stay valid. The NPU then writes
	 * its results to memory without snooping, and the cDSP, whose context banks are IO-coherent, reads the stale lines
	 * from the CPU cache instead: wrong inputs for the layers after the NPU part, different at every load (journal
	 * #195). So drop the lines too. No-op for IO-coherent devices (the cDSP).
	 */
	if (!dev_is_dma_coherent(a->dev)) {
		dma_sync_sgtable_for_cpu(a->dev, &x->sgt, DMA_BIDIRECTIONAL);
		dma_sync_sgtable_for_device(a->dev, &x->sgt, DMA_BIDIRECTIONAL);
	}
	x->mapped = true; return &x->sgt;
}
static void xb_unmap(struct dma_buf_attachment *a, struct sg_table *t, enum dma_data_direction dir)
{
	struct xattach *x = a->priv; x->mapped = false; dma_unmap_sgtable(a->dev, t, dir, 0);
}
static int xb_begin_cpu(struct dma_buf *d, enum dma_data_direction dir)
{
	struct xbuf *b = d->priv; struct xattach *x;
	mutex_lock(&b->lock);
	list_for_each_entry(x, &b->attachments, list) if (x->mapped) dma_sync_sgtable_for_cpu(x->dev, &x->sgt, dir);
	mutex_unlock(&b->lock); return 0;
}
static int xb_end_cpu(struct dma_buf *d, enum dma_data_direction dir)
{
	struct xbuf *b = d->priv; struct xattach *x;
	mutex_lock(&b->lock);
	list_for_each_entry(x, &b->attachments, list) if (x->mapped) dma_sync_sgtable_for_device(x->dev, &x->sgt, dir);
	mutex_unlock(&b->lock); return 0;
}
static int xb_mmap(struct dma_buf *d, struct vm_area_struct *vma) { struct xbuf *b = d->priv; return vm_map_pages(vma, b->pages, b->npages); }
static int xb_vmap(struct dma_buf *d, struct iosys_map *map)
{
	struct xbuf *b = d->priv;
	mutex_lock(&b->lock);
	if (!b->vmap_cnt) b->vaddr = vmap(b->pages, b->npages, VM_MAP, PAGE_KERNEL);
	if (!b->vaddr) { mutex_unlock(&b->lock); return -ENOMEM; }
	b->vmap_cnt++; iosys_map_set_vaddr(map, b->vaddr); mutex_unlock(&b->lock); return 0;
}
static void xb_vunmap(struct dma_buf *d, struct iosys_map *map)
{
	struct xbuf *b = d->priv;
	mutex_lock(&b->lock); if (!--b->vmap_cnt) { vunmap(b->vaddr); b->vaddr = NULL; } mutex_unlock(&b->lock);
}
static void xb_release(struct dma_buf *d)
{
	struct xbuf *b = d->priv; pgoff_t i;
	for (i = 0; i < b->npages; i++) __free_page(b->pages[i]);
	alloc_total -= b->size; kvfree(b->pages); kfree(b);
}
static const struct dma_buf_ops xion_ops = {
	.attach = xb_attach, .detach = xb_detach, .map_dma_buf = xb_map, .unmap_dma_buf = xb_unmap,
	.begin_cpu_access = xb_begin_cpu, .end_cpu_access = xb_end_cpu, .mmap = xb_mmap,
	.vmap = xb_vmap, .vunmap = xb_vunmap, .release = xb_release,
};

static int xion_alloc(struct ion_allocation_data *a)
{
	DEFINE_DMA_BUF_EXPORT_INFO(info); struct xbuf *b; struct dma_buf *d; pgoff_t i; int fd;

	if (!a->len || a->len > ION_MAX_ALLOC) return -EINVAL;
	if (!(a->heap_id_mask & BIT(ION_SYSTEM_HEAP_ID))) return -ENODEV;
	b = kzalloc(sizeof(*b), GFP_KERNEL); if (!b) return -ENOMEM;
	b->size = PAGE_ALIGN(a->len); b->npages = b->size >> PAGE_SHIFT;
	mutex_init(&b->lock); INIT_LIST_HEAD(&b->attachments);
	b->pages = kvcalloc(b->npages, sizeof(*b->pages), GFP_KERNEL);
	if (!b->pages) goto fail;
	for (i = 0; i < b->npages; i++) {
		b->pages[i] = alloc_page(GFP_KERNEL | __GFP_ZERO | __GFP_NOWARN);
		if (!b->pages[i]) goto fail_pages;
	}
	info.ops = &xion_ops; info.size = b->size; info.flags = O_RDWR; info.priv = b;
	d = dma_buf_export(&info);
	if (IS_ERR(d)) goto fail_pages;
	fd = dma_buf_fd(d, O_CLOEXEC);
	if (fd < 0) { dma_buf_put(d); return fd; }	/* release frees the pages */
	alloc_total += b->size; a->fd = fd;
	return 0;
fail_pages:
	while (i--) __free_page(b->pages[i]);
	kvfree(b->pages);
fail:
	kfree(b); return -ENOMEM;
}

static long xion_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	void __user *u = (void __user *)arg;

	if (cmd == ION_IOC_ALLOC) {
		struct ion_allocation_data a; int ret;
		if (copy_from_user(&a, u, sizeof(a))) return -EFAULT;
		ret = xion_alloc(&a);
		if (ret) return ret;
		return copy_to_user(u, &a, sizeof(a)) ? -EFAULT : 0;	/* fd stays open on a copy failure, as in ION */
	}
	if (cmd == ION_IOC_HEAP_QUERY) {
		struct ion_heap_query q; struct ion_heap_data h = { .name = "system", .type = 0, .heap_id = ION_SYSTEM_HEAP_ID };
		if (copy_from_user(&q, u, sizeof(q))) return -EFAULT;
		if (q.heaps && q.cnt >= 1 && copy_to_user(u64_to_user_ptr(q.heaps), &h, sizeof(h))) return -EFAULT;
		q.cnt = 1;
		return copy_to_user(u, &q, sizeof(q)) ? -EFAULT : 0;
	}
	return -ENOTTY;
}

static const struct file_operations xion_fops = { .owner = THIS_MODULE, .unlocked_ioctl = xion_ioctl, .compat_ioctl = xion_ioctl };
static struct miscdevice xion_dev = { .minor = MISC_DYNAMIC_MINOR, .name = "ion", .fops = &xion_fops, .mode = 0666 };
module_misc_device(xion_dev);
MODULE_DESCRIPTION("SC-51A: minimal Android ION (system heap) for the stock NPU user space");
MODULE_LICENSE("GPL");
MODULE_IMPORT_NS("DMA_BUF");
