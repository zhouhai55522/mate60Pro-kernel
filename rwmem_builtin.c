// SPDX-License-Identifier: GPL-2.0
/*
 * Built-in memory R/W driver for Huawei 5.10.274.
 * Physical read/write: manual page-table walk + vmap Device-nGnRnE
 * (bypasses L1/L2/SLC cache -> not detectable by user-space Flush+Reload).
 *
 * Interface: prctl custom commands only (no /dev node, no fd).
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

/* prctl custom command interface (52pojie KPM convention) */
struct rwmem_prctl_op {
	pid_t pid;
	unsigned long addr;
	void __user *buf;
	size_t size;
};

#define PRCTL_MEM_READ   0x4D454D01
#define PRCTL_MEM_WRITE  0x4D454D02
#define PRCTL_GET_PID    0x4D454D03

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

/*
 * Map one RAM page as Device-nGnRnE via vmap (ioremap refuses RAM),
 * then copy with memcpy_fromio / memcpy_toio so no cache line is allocated.
 */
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
 * prctl(PRCTL_MEM_READ/WRITE, &op) handler.
 * Returns -ENOSYS when the command is not ours so the caller keeps
 * walking the original prctl path.
 */
long rwmem_prctl_dispatch(int option, unsigned long arg2)
{
	struct rwmem_prctl_op op;
	void *kbuf;
	long ret;

	if (option == PRCTL_GET_PID)
		return (long)current->pid;

	if (option != PRCTL_MEM_READ && option != PRCTL_MEM_WRITE)
		return -ENOSYS;

	if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
		return -EFAULT;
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
EXPORT_SYMBOL(rwmem_prctl_dispatch);

static int __init rwmem_builtin_init(void)
{
	pr_info("rwmem: Device-nGnRnE prctl-only physical R/W driver built-in\n");
	return 0;
}
late_initcall(rwmem_builtin_init);
