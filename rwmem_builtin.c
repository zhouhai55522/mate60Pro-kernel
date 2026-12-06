// SPDX-License-Identifier: GPL-2.0
/*
 * Built-in memory R/W driver for Huawei 5.10.274.
 * Physical read/write: manual page-table walk + vmap Device-nGnRnE
 * (bypasses L1/L2/SLC cache -> not detectable by user-space Flush+Reload).
 *
 * Interface: prctl custom commands only (no /dev node, no fd, no logging,
 * no exported symbol, all helpers static).
 */
#include <linux/module.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/pid.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/vmalloc.h>
#include <linux/version.h>
#include <asm/pgtable.h>
#include <asm/page.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/spinlock.h>

/* prctl custom command interface (52pojie KPM convention) */
struct rwmem_prctl_op {
	pid_t pid;
	unsigned long addr;
	void __user *buf;
	size_t size;
	u64 key;
};

#define PRCTL_MEM_READ   0x4D454D01
#define PRCTL_MEM_WRITE  0x4D454D02
#define PRCTL_GET_PID    0x4D454D03
#define PRCTL_TOUCH      0x4D545001
#define RWMEM_KEY        0x52574d454d5f4b59ULL /* "RWME_MKY" */

/* ---- kernel-level touch injection (no /dev/uinput, no fd) ----
 * Equivalent to touchmirror mode 1: a virtual touch input device owned
 * by the framework (ueventd gives /dev/input/eventX 0660 root:input),
 * fed with MT-B events straight from the kernel. */
struct rwmem_touch_op {
	int x;
	int y;
	int action; /* 0 down, 1 move, 2 up, 3 tap */
	u64 key;
};

static struct input_dev *rw_vdev;
static DEFINE_SPINLOCK(rw_touch_lock);
static int rw_x_max = 1260;
static int rw_y_max = 2720;

static int rw_touch_connect(struct input_handler *h, struct input_dev *dev,
			    const struct input_device_id *id)
{
	if (test_bit(EV_ABS, dev->evbit) &&
	    test_bit(ABS_MT_POSITION_X, dev->absbit) &&
	    test_bit(ABS_MT_POSITION_Y, dev->absbit)) {
		spin_lock(&rw_touch_lock);
		rw_x_max = input_abs_get_max(dev, ABS_MT_POSITION_X);
		rw_y_max = input_abs_get_max(dev, ABS_MT_POSITION_Y);
		spin_unlock(&rw_touch_lock);
	}
	return -ENODEV; /* observe only, never claim the device */
}

static const struct input_device_id rw_touch_ids[] = {
	{ .driver_info = 1 },
	{ },
};

static struct input_handler rw_touch_handler = {
	.name       = "rwmem_touch",
	.id_table   = rw_touch_ids,
	.connect    = rw_touch_connect,
	.disconnect = NULL,
};

static void rw_touch_event(int x, int y, int action)
{
	struct input_dev *dev;

	spin_lock(&rw_touch_lock);
	dev = rw_vdev;
	spin_unlock(&rw_touch_lock);
	if (!dev)
		return;

	switch (action) {
	case 0: /* down */
		input_mt_slot(dev, 0);
		input_mt_report_slot_state(dev, MT_TOOL_FINGER, true);
		input_report_key(dev, BTN_TOUCH, 1);
		input_report_abs(dev, ABS_MT_POSITION_X, x);
		input_report_abs(dev, ABS_MT_POSITION_Y, y);
		input_report_abs(dev, ABS_MT_PRESSURE, 50);
		input_report_abs(dev, ABS_MT_TOUCH_MAJOR, 10);
		input_sync(dev);
		break;
	case 1: /* move */
		input_mt_slot(dev, 0);
		input_report_abs(dev, ABS_MT_POSITION_X, x);
		input_report_abs(dev, ABS_MT_POSITION_Y, y);
		input_sync(dev);
		break;
	case 2: /* up */
		input_mt_slot(dev, 0);
		input_mt_report_slot_state(dev, MT_TOOL_FINGER, false);
		input_report_key(dev, BTN_TOUCH, 0);
		input_sync(dev);
		break;
	case 3: /* tap */
		rw_touch_event(x, y, 0);
		rw_touch_event(x, y, 2);
		break;
	}
}

static phys_addr_t rw_translate(struct mm_struct *mm, unsigned long va)
{
	pgd_t *pgd;
	p4d_t *p4d;
	pud_t *pud;
	pmd_t *pmd;
	pte_t *pte;
	phys_addr_t pa;

	pgd = pgd_offset(mm, va);
	if (pgd_none(*pgd) || pgd_bad(*pgd))
		return 0;
	p4d = p4d_offset(pgd, va);
	if (p4d_none(*p4d) || p4d_bad(*p4d))
		return 0;
	pud = pud_offset(p4d, va);
	if (pud_none(*pud) || pud_bad(*pud))
		return 0;
	pmd = pmd_offset(pud, va);
	if (pmd_none(*pmd) || pmd_bad(*pmd))
		return 0;
	pte = pte_offset_kernel(pmd, va);
	if (!pte || pte_none(*pte) || !pte_present(*pte))
		return 0;

	pa = (phys_addr_t)(pte_pfn(*pte) << PAGE_SHIFT) + (va & (PAGE_SIZE - 1));
	pte_unmap(pte);
	return pa;
}

static int rw_read_phys(phys_addr_t pa, void *kbuf, size_t size)
{
	struct page *page = pfn_to_page(__phys_to_pfn(pa));
	size_t offset = pa & (PAGE_SIZE - 1);
	size_t chunk = min_t(size_t, size, PAGE_SIZE - offset);
	void *mapped;

	if (!pfn_valid(__phys_to_pfn(pa)))
		return -EIO;

	mapped = vmap(&page, 1, VM_MAP, pgprot_noncached(PAGE_KERNEL));
	if (!mapped)
		return -EIO;

	memcpy_fromio(kbuf, (void __iomem *)(mapped + offset), chunk);
	vunmap(mapped);
	return chunk;
}

static int rw_write_phys(phys_addr_t pa, const void *kbuf, size_t size)
{
	struct page *page = pfn_to_page(__phys_to_pfn(pa));
	size_t offset = pa & (PAGE_SIZE - 1);
	size_t chunk = min_t(size_t, size, PAGE_SIZE - offset);
	void *mapped;

	if (!pfn_valid(__phys_to_pfn(pa)))
		return -EIO;

	mapped = vmap(&page, 1, VM_MAP, pgprot_noncached(PAGE_KERNEL));
	if (!mapped)
		return -EIO;

	memcpy_toio((void __iomem *)(mapped + offset), kbuf, chunk);
	vunmap(mapped);
	return chunk;
}

static int rw_read_mem(pid_t pid, unsigned long addr, void *kbuf, size_t size)
{
	struct pid *pid_struct;
	struct task_struct *task;
	struct mm_struct *mm;
	size_t done = 0;
	int ret = 0;

	pid_struct = find_get_pid(pid);
	if (!pid_struct)
		return -ESRCH;
	task = get_pid_task(pid_struct, PIDTYPE_PID);
	put_pid(pid_struct);
	if (!task)
		return -ESRCH;

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -ESRCH;
	}

	while (done < size) {
		phys_addr_t pa = rw_translate(mm, addr + done);
		int n;

		if (!pa) {
			ret = -EFAULT;
			break;
		}
		n = rw_read_phys(pa, (char *)kbuf + done, size - done);
		if (n <= 0) {
			ret = -EIO;
			break;
		}
		done += n;
	}

	mmput(mm);
	put_task_struct(task);
	return ret ? ret : (int)done;
}

static int rw_write_mem(pid_t pid, unsigned long addr, const void *kbuf, size_t size)
{
	struct pid *pid_struct;
	struct task_struct *task;
	struct mm_struct *mm;
	size_t done = 0;
	int ret = 0;

	pid_struct = find_get_pid(pid);
	if (!pid_struct)
		return -ESRCH;
	task = get_pid_task(pid_struct, PIDTYPE_PID);
	put_pid(pid_struct);
	if (!task)
		return -ESRCH;

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -ESRCH;
	}

	while (done < size) {
		phys_addr_t pa = rw_translate(mm, addr + done);
		int n;

		if (!pa) {
			ret = -EFAULT;
			break;
		}
		n = rw_write_phys(pa, (const char *)kbuf + done, size - done);
		if (n <= 0) {
			ret = -EIO;
			break;
		}
		done += n;
	}

	mmput(mm);
	put_task_struct(task);
	return ret ? ret : (int)done;
}

/*
 * prctl(PRCTL_MEM_READ/WRITE, &op) handler, called from kernel/sys.c.
 * Returns -ENOSYS when the command is not ours so the caller keeps
 * walking the original prctl path. Key-gated against external callers.
 */
long rwmem_prctl_dispatch(int option, unsigned long arg2)
{
	struct rwmem_prctl_op op;
	void *kbuf;
	long ret;

	if (option == PRCTL_GET_PID)
		return (long)current->pid;

	if (option == PRCTL_TOUCH) {
		struct rwmem_touch_op top;
		if (copy_from_user(&top, (void __user *)arg2, sizeof(top)))
			return -EFAULT;
		if (top.key != RWMEM_KEY)
			return -EINVAL;
		rw_touch_event(top.x, top.y, top.action);
		return 0;
	}

	if (option != PRCTL_MEM_READ && option != PRCTL_MEM_WRITE)
		return -ENOSYS;

	if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;
	if (!op.size || op.size > 1024 * 1024)
		return -EINVAL;
	if (!access_ok(op.buf, op.size))
		return -EFAULT;

	kbuf = kmalloc(op.size, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	if (option == PRCTL_MEM_WRITE) {
		if (copy_from_user(kbuf, op.buf, op.size)) {
			kfree(kbuf);
			return -EFAULT;
		}
		ret = rw_write_mem(op.pid, op.addr, kbuf, op.size);
	} else {
		ret = rw_read_mem(op.pid, op.addr, kbuf, op.size);
		if (ret > 0 &&
		    copy_to_user(op.buf, kbuf, ret))
			ret = -EFAULT;
	}

	kfree(kbuf);
	return ret;
}

static int __init rwmem_builtin_init(void)
{
	int ret;

	ret = input_register_handler(&rw_touch_handler);
	if (ret)
		return ret;

	rw_vdev = input_allocate_device();
	if (!rw_vdev)
		return -ENOMEM;

	rw_vdev->name = "input_mt_wrapper";
	rw_vdev->phys = "i2c-2-0038/input0";
	rw_vdev->id.bustype = BUS_VIRTUAL;
	rw_vdev->id.vendor = 0x0000;
	rw_vdev->id.product = 0x0000;

	set_bit(EV_ABS, rw_vdev->evbit);
	set_bit(EV_KEY, rw_vdev->evbit);
	set_bit(BTN_TOUCH, rw_vdev->keybit);

	input_set_abs_params(rw_vdev, ABS_MT_POSITION_X, 0, rw_x_max, 0, 0);
	input_set_abs_params(rw_vdev, ABS_MT_POSITION_Y, 0, rw_y_max, 0, 0);
	input_set_abs_params(rw_vdev, ABS_MT_PRESSURE, 0, 255, 0, 0);
	input_set_abs_params(rw_vdev, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(rw_vdev, ABS_MT_TRACKING_ID, 0, 15, 0, 0);

	ret = input_mt_init_slots(rw_vdev, 16, 0);
	if (ret) {
		input_free_device(rw_vdev);
		rw_vdev = NULL;
		return ret;
	}

	ret = input_register_device(rw_vdev);
	if (ret) {
		input_free_device(rw_vdev);
		rw_vdev = NULL;
		return ret;
	}

	return 0;
}
late_initcall(rwmem_builtin_init);
