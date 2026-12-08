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
#include <linux/sched/mm.h>
#include <linux/pid.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/vmalloc.h>
#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/timekeeping.h>
#include <asm/pgtable.h>
#include <asm/page.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/sched/signal.h>
#include <linux/delay.h>
#include <linux/string.h>
#include <asm/processor.h>
#include <asm/pointer_auth.h>
#include <asm/tlbflush.h>
#include <asm/cacheflush.h>
#include <asm/set_memory.h>
#include <linux/kallsyms.h>
#include <linux/spinlock.h>
#include <linux/syscalls.h>
#include <asm/syscall.h>
#include <asm/unistd.h>
#include <linux/socket.h>
#include <linux/in.h>
#include <linux/fb.h>
#include <linux/dma-buf.h>
#include <linux/dma-mapping.h>
#include <linux/scatterlist.h>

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
#define PRCTL_INJECT     0x4D4E4A01  /* 内核注入: 无 ptrace, PAC 签名 */
#define PRCTL_INJECT2    0x4D4E4A02  /* B方案: SIGSTOP + PC 劫持 stub */
#define PRCTL_INJECT3    0x4D4E4A03  /* GOT劫持: 不 SIGSTOP, 不碰 PC */
#define PRCTL_GOT_HEAL   0x4D4E4A04
#define PRCTL_DRAW       0x4D445201ULL  /* "MDR1" 开/关 fb0 直绘 */  /* 蹦床调用: 内核物理写恢复 GOT 槽 */
#define RWMEM_KEY        0x52574d454d5f4b59ULL /* "RWME_MKY" */

/* 内核层封号诊断模块（定义于文件末尾，此处前置声明） */
long rw_diag_dispatch(int option, unsigned long arg2);
void rw_diag_init(void);
void rw_diag_net_connect(u32 ip_be, u16 port);
void rw_diag_net_send(size_t len);
static void rw_diag_add(u32 type, u32 a, u32 b, u32 c, u32 d);
static pid_t rw_diag_pid;
static int rw_diag_on;

/* fb0 直绘状态（定义于文件末尾直绘段，dispatch 前置引用） */
static int rw_draw_on;
static u32 rw_draw_tick;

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

struct rwmem_inject_op {
	pid_t pid;
	unsigned long dlopen_off; /* dlopen 在 libdl.so 内的偏移 (注入器算好) */
	char path[256];           /* 寄生 so 路径 */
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
	if (pud_sect(*pud)) {
		/* 1GB 大页映射 (华为系统库可能用) */
		pa = (phys_addr_t)(pud_pfn(*pud) << PUD_SHIFT) +
		     (va & (PUD_SIZE - 1));
		return pa;
	}
	pmd = pmd_offset(pud, va);
	if (pmd_none(*pmd) || pmd_bad(*pmd))
		return 0;
	if (pmd_sect(*pmd)) {
		/* 2MB 大页映射 (华为 .z.so 等系统库) */
		pa = (phys_addr_t)(pmd_pfn(*pmd) << PMD_SHIFT) +
		     (va & (PMD_SIZE - 1));
		return pa;
	}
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

	/* 普通缓存映射 + memcpy: 走标准缓存一致性, 跨核/icache 由调用方 flush */
	mapped = vmap(&page, 1, VM_MAP, PAGE_KERNEL);
	if (!mapped)
		return -EIO;

	memcpy(mapped + offset, kbuf, chunk);
	vunmap(mapped);
	return chunk;
}

/* 刷目标进程用户代码页的 dcache/icache (ptrace 同款 flush_ptrace_access 路径)。
 * 内核经物理直写改用户代码后必须做这一步, 否则目标核可能执行到缓存里的旧零数据。 */
static void rw_flush_user_icode(struct mm_struct *mm, unsigned long va, size_t len)
{
	phys_addr_t pa = rw_translate(mm, va);
	unsigned long pfn;
	struct page *page;
	void *kaddr;

	if (!pa)
		return;
	pfn = __phys_to_pfn(pa);
	if (!pfn_valid(pfn))
		return;
	page = pfn_to_page(pfn);
	kaddr = vmap(&page, 1, VM_MAP, PAGE_KERNEL);
	if (!kaddr)
		return;
	sync_icache_aliases(kaddr + (pa & (PAGE_SIZE - 1)), len);
	vunmap(kaddr);
}

/* 懒加载页 fault-in: 目标进程某些 GOT 页未访问过, 页表无映射, 读写前先逼出来 */
static int rw_fault_page(struct mm_struct *mm, unsigned long va)
{
	struct page *page = NULL;
	int ret;

	mmap_read_lock(mm);
	ret = get_user_pages_remote(mm, va & PAGE_MASK, 1,
				    FOLL_FORCE | FOLL_WRITE, &page, NULL, NULL);
	mmap_read_unlock(mm);
	if (ret == 1) {
		put_page(page);
		return 0;
	}
	return -EIO;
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
			rw_fault_page(mm, addr + done);
			pa = rw_translate(mm, addr + done);
		}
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
		phys_addr_t pa;
		int n;

		/* 写前必 fault-in: 强制 COW, 防止物理写穿共享 file-backed 页,
		 * 否则会把同一系统库的其它进程(如 system_server)一起改掉 */
		rw_fault_page(mm, addr + done);
		pa = rw_translate(mm, addr + done);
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

/* ---- 内核注入 (无 ptrace, PAC 签名) ---- */
static unsigned long rw_vma_base_named(struct mm_struct *mm, const char *sub)
{
	struct vm_area_struct *vma;

	for (vma = mm->mmap; vma; vma = vma->vm_next) {
		const char *n;

		if (!vma->vm_file)
			continue;
		n = vma->vm_file->f_path.dentry->d_name.name;
		if (n && strstr(n, sub))
			return vma->vm_start;
	}
	return 0;
}

static unsigned long rw_sign_user_lr(struct task_struct *tsk, unsigned long lr)
{
#ifdef CONFIG_ARM64_PTR_AUTH
	if (system_supports_address_auth()) {
		ptrauth_keys_install_user(&tsk->thread.keys_user);
		isb();
		asm volatile("paciasp" : "+r"(lr));
		isb();
		ptrauth_keys_switch_kernel(&current->thread.keys_kernel);
		isb();
	}
#endif
	return lr;
}

/* ---- B方案: 内核注入 stub (无 ptrace, 无 PAC 签名) ----
 * 内核直接改目标线程 PC 跳到远程映射的 stub: 保存 x0-x18/x19/x29/x30
 * -> dlopen 寄生 so -> 恢复全部寄存器 -> br x17 跳回原始 PC。
 * x30 不参与跳转, 无 PAC 认证问题; 原始 PC 无签名, br 安全。
 * stub 放在远程页表直映的用户 RWX 页, 不建 VMA, maps 不可见。
 */
struct rwmem_inject2_op {
	pid_t pid;
	unsigned long dlopen_off;  /* dlopen 在 libdl.so 偏移 */
	unsigned long hook_sym_off;/* 被劫持函数在 libc.so 偏移 (默认 __android_log_print) */
	char path[256];
	u64 key;
};

struct rwmem_got_op {
	pid_t pid;
	unsigned long dlopen_off;  /* dlopen 在 libdl.so 偏移 */
	unsigned long slot_va;     /* 目标 GOT 槽的用户 VA */
	unsigned long orig_va;     /* 槽内原函数地址 */
	char path[256];
	u64 key;
};

struct rwmem_stub_op {
	pid_t pid;
	unsigned long hook_va;     /* 要 inline hook 的函数 VA */
	unsigned long stub_va;     /* 0 = 内核分配远程 RWX 页并回填 */
	unsigned char stub[224];   /* 用户态传入 stub 机器码 */
	u32 stub_len;              /* stub 字节数, 4 对齐, <= 224 */
	u64 key;
};

/* 已分配的远程页 VA 记录 (这些页不建 VMA, VMA 扫描看不到, 需单独记录) */
static unsigned long rw_used_vas[256];
static int rw_used_va_count;

/* 记录已分配的远程页 VA */
static void rw_record_va(unsigned long va)
{
	int i;
	for (i = 0; i < rw_used_va_count; i++)
		if (rw_used_vas[i] == va)
			return;
	if (rw_used_va_count < 256)
		rw_used_vas[rw_used_va_count++] = va;
}

/* 目标 mm 中找一块 0x10000 的空闲 VA (高地址区, 不建 VMA, maps 不可见) */
static unsigned long rw_find_free_va(struct mm_struct *mm)
{
	struct vm_area_struct *vma;
	unsigned long cand = 0x6f00000000ULL;
	int i, again;

	for (again = 0; again < 64; again++) {
		/* 1) 跳过已分配记录 */
		for (i = 0; i < rw_used_va_count; i++) {
			if (cand >= rw_used_vas[i] &&
			    cand < rw_used_vas[i] + 0x10000)
				cand = (rw_used_vas[i] + 0x10000 + 0xfff) & ~0xfffUL;
		}
		/* 2) 跳过已有 VMA */
		for (vma = mm->mmap; vma; vma = vma->vm_next) {
			if (vma->vm_end <= cand)
				continue;
			if (vma->vm_start >= cand + 0x10000)
				break;
			cand = (vma->vm_end + 0xfff) & ~0xfffUL;
			if (cand < vma->vm_end)
				return 0;
		}
		/* 3) 再查一遍记录 + 页表真实映射, 干净才返回 */
		{
			int busy = 0;
			for (i = 0; i < rw_used_va_count; i++) {
				if (cand >= rw_used_vas[i] &&
				    cand < rw_used_vas[i] + 0x10000) {
					busy = 1;
					cand = (rw_used_vas[i] + 0x10000 + 0xfff) & ~0xfffUL;
					break;
				}
			}
			/* 记录池满时防重复返回同一 VA: 用页表确认真的没映射 */
			if (!busy && rw_translate(mm, cand) != 0) {
				busy = 1;
				cand = (cand + 0x10000 + 0xfff) & ~0xfffUL;
			}
			if (!busy)
				return cand;
		}
	}
	return 0;
}

/* 在目标 mm 页表中把 VA 映射到新物理页 (用户 RWX, 内核侧写码/写数据) */
static unsigned long rw_map_remote(struct mm_struct *mm, unsigned long va)
{
	struct page *page;
	phys_addr_t pa;
	pgd_t *pgd; p4d_t *p4d; pud_t *pud; pmd_t *pmd; pte_t *pte;
	pgprot_t prot;

	page = alloc_page(GFP_KERNEL);
	if (!page)
		return 0;
	pa = page_to_phys(page);

	pgd = pgd_offset(mm, va);
	if (pgd_none(*pgd) || pgd_bad(*pgd))
		goto err_page;
	p4d = p4d_alloc(mm, pgd, va);
	if (!p4d)
		goto err_page;
	pud = pud_alloc(mm, p4d, va);
	if (!pud)
		goto err_page;
	pmd = pmd_alloc(mm, pud, va);
	if (!pmd)
		goto err_page;
	pte = pte_alloc_map(mm, pmd, va);
	if (!pte)
		goto err_page;
	if (pte_present(*pte)) {
		pte_unmap(pte);
		goto err_page;  /* 已映射 */
	}

	/* 用户态 RWX: 可执行(UXN=0)+可写(PTE_WRITE), PXN 禁止内核执行 */
	prot = __pgprot(pgprot_val(PAGE_SHARED_EXEC) | PTE_WRITE | PTE_DIRTY);
	set_pte(pte, pfn_pte(pa >> PAGE_SHIFT, prot));
	pte_unmap(pte);
	/* 此内核无 flush_tlb_mm_range, 用单页刷新 (无需 VMA) */
	__flush_tlb_page_nosync(mm, va);
	__tlbi_sync_s1ish();
	return va;
err_page:
	__free_page(page);
	return 0;
}

/*
 * stub (arm64, 内核构造):
 *   adr x0, path          ; x0 = 路径 (stub 数据区)
 *   mov x1, #2            ; RTLD_NOW
 *   adr x2, dlopen_slot   ; x2 = &dlopen_ptr
 *   ldr x2, [x2]
 *   blr x2                ; dlopen(path, RTLD_NOW)
 *   adr x2, orig_slot
 *   ldr x2, [x2]
 *   br  x2                ; 跳回原函数 (GOT 已由 stub 自恢复)
 */
static const u32 rw_stub_code[] = {
	0x10000020, /* adr x0, #4   (path 在 +16) */
	0xD2800041, /* mov x1, #2   */
	0x10000062, /* adr x2, #12  (dlopen_slot 在 +32) */
	0xF9400042, /* ldr x2, [x2] */
	0xD63F0040, /* blr x2       */
	0x100000A2, /* adr x2, #20  (orig_slot 在 +48) */
	0xF9400042, /* ldr x2, [x2] */
	0xD61F0040, /* br  x2       */
};

/* 构造 stub 机器码: 保存现场 -> dlopen -> 恢复现场 -> br x17(原始 PC)
 * 原始 PC 不是签名值, br 直接跳回中断点; x30 原样恢复给被中断函数。
 * x19/x20 原值先压栈保存 (stp pre-index), 用 x19 当保存区基址,
 * 结束后 ldp 恢复; 所有固定指令编码已用 NDK 汇编器核对。 */
static int rw_build_stub(u32 *code, unsigned long save_area,
			 unsigned long path, unsigned long dlopen_slot,
			 unsigned long pc_slot)
{
	int i = 0;
	static const u8 regs[20] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,30};
	int k;

	/* 原 x19,x20 压栈 (sp -= 16), 之后 x19 可安全当基址 */
	code[i++] = 0xA9BF53F3u; /* stp x19, x20, [sp, #-16]! */

	/* x19 = save_area */
	code[i++] = 0xD2800000u | 19u | (((save_area >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 19u | (((save_area >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 19u | (((save_area >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 19u | (((save_area >> 48) & 0xFFFFu) << 5);

	/* 保存 x0-x18,x30 到 save_area (10 对 stp) */
	for (k = 0; k < 20; k += 2) {
		u32 imm7 = (u32)(k * 8) / 8;
		code[i++] = 0xA9000000u | (imm7 << 15) |
			    ((u32)regs[k+1] << 10) | (19u << 5) | regs[k];
	}
	/* 保存 x29 -> [x19, #168] */
	code[i++] = 0xF9000000u | ((168u / 8u) << 10) | (19u << 5) | 29u;

	/* x0 = path */
	code[i++] = 0xD2800000u | 0u | (((path >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 0u | (((path >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 0u | (((path >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 0u | (((path >> 48) & 0xFFFFu) << 5);
	/* x1 = 2 (RTLD_NOW) */
	code[i++] = 0xD2800041u;
	/* x2 = dlopen_slot; ldr x2,[x2] */
	code[i++] = 0xD2800000u | 2u | (((dlopen_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 2u | (((dlopen_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 2u | (((dlopen_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 2u | (((dlopen_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xF9400042u; /* ldr x2, [x2] */
	code[i++] = 0xD63F0040u; /* blr x2 */

	/* 恢复 x0-x18,x30 */
	for (k = 0; k < 20; k += 2) {
		u32 imm7 = (u32)(k * 8) / 8;
		code[i++] = 0xA9400000u | (imm7 << 15) |
			    ((u32)regs[k+1] << 10) | (19u << 5) | regs[k];
	}
	/* 恢复 x29 */
	code[i++] = 0xF9400000u | ((168u / 8u) << 10) | (19u << 5) | 29u;
	/* 恢复原 x19,x20 并还原 sp */
	code[i++] = 0xA8C153F3u; /* ldp x19, x20, [sp], #16 */

	/* x17 = pc_slot; ldr x17,[x17]; br x17 (跳回中断点) */
	code[i++] = 0xD2800000u | 17u | (((pc_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 17u | (((pc_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 17u | (((pc_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 17u | (((pc_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xF9400231u; /* ldr x17, [x17] */
	code[i++] = 0xD61F0220u; /* br x17 */
	return i;
}

/* GOT 蹦床: 由游戏正常调用流经 PLT->GOT 进入, 无 SIGSTOP 无 PC 劫持。
 * 进入时 x0-x7=原函数参数, x30=调用者返回地址(无 PAC)。
 * 栈上开保存区 -> 一次性 dlopen -> prctl 让内核自愈 GOT 槽 -> 恢复现场
 * -> br x17 尾跳原函数。自愈后槽内恢复原值, 静态痕迹归零。 */
static int rw_build_got_stub(u32 *code, unsigned long path,
			     unsigned long dlopen_slot, unsigned long orig_slot,
			     unsigned long flag_slot, unsigned long heal_slot)
{
	int i = 0;
	static const u8 regs[20] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,30};
	int k;

	code[i++] = 0xA9BF53F3u; /* stp x19, x20, [sp, #-16]! */
	code[i++] = 0xD10803FFu; /* sub sp, sp, #0x200 */
	code[i++] = 0x910003F3u; /* mov x19, sp */

	for (k = 0; k < 20; k += 2) {
		u32 imm7 = (u32)(k * 8) / 8;
		code[i++] = 0xA9000000u | (imm7 << 15) |
			    ((u32)regs[k+1] << 10) | (19u << 5) | regs[k];
	}
	code[i++] = 0xF900567Du; /* str x29, [x19, #168] */

	/* x0 = &flag; ldr w1,[x0]; cbnz w1,skip (偏移固定24条) */
	code[i++] = 0xD2800000u | 0u | (((flag_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 0u | (((flag_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 0u | (((flag_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 0u | (((flag_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xB9400001u; /* ldr w1, [x0] */
	code[i++] = 0x35000301u; /* cbnz w1, skip (imm19=24) */
	code[i++] = 0x52800042u; /* mov w2, #1 */
	code[i++] = 0xB9000002u; /* str w2, [x0] (先置位防重入) */

	/* x0 = path */
	code[i++] = 0xD2800000u | 0u | (((path >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 0u | (((path >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 0u | (((path >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 0u | (((path >> 48) & 0xFFFFu) << 5);
	/* x1 = 2 (RTLD_NOW) */
	code[i++] = 0xD2800041u;
	/* x2 = dlopen_slot; ldr x2,[x2]; blr x2 */
	code[i++] = 0xD2800000u | 2u | (((dlopen_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 2u | (((dlopen_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 2u | (((dlopen_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 2u | (((dlopen_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xF9400042u; /* ldr x2, [x2] */
	code[i++] = 0xD63F0040u; /* blr x2 */

	/* prctl(PRCTL_GOT_HEAL=0x4D4E4A04, &heal_slot) — 内核物理写恢复 GOT 槽 */
	code[i++] = 0xD2894080u; /* mov x0, #0x4A04 */
	code[i++] = 0xF2A9A9C0u; /* movk x0, #0x4D4E, lsl #16 */
	code[i++] = 0xF2C00000u; /* movk x0, #0, lsl #32 */
	code[i++] = 0xF2E00000u; /* movk x0, #0, lsl #48 */
	code[i++] = 0xD2800000u | 1u | (((heal_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 1u | (((heal_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 1u | (((heal_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 1u | (((heal_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xD28014E8u; /* mov x8, #167 (__NR_prctl) */
	code[i++] = 0xD4000001u; /* svc #0 */

	/* skip: 恢复现场 */
	for (k = 0; k < 20; k += 2) {
		u32 imm7 = (u32)(k * 8) / 8;
		code[i++] = 0xA9400000u | (imm7 << 15) |
			    ((u32)regs[k+1] << 10) | (19u << 5) | regs[k];
	}
	code[i++] = 0xF940567Du; /* ldr x29, [x19, #168] */
	code[i++] = 0x910803FFu; /* add sp, sp, #0x200 */
	code[i++] = 0xA8C153F3u; /* ldp x19, x20, [sp], #16 */

	/* x17 = &orig; ldr x17,[x17]; br x17 尾跳原函数 */
	code[i++] = 0xD2800000u | 17u | (((orig_slot >> 0) & 0xFFFFu) << 5);
	code[i++] = 0xF2A00000u | 17u | (((orig_slot >> 16) & 0xFFFFu) << 5);
	code[i++] = 0xF2C00000u | 17u | (((orig_slot >> 32) & 0xFFFFu) << 5);
	code[i++] = 0xF2E00000u | 17u | (((orig_slot >> 48) & 0xFFFFu) << 5);
	code[i++] = 0xF9400231u; /* ldr x17, [x17] */
	code[i++] = 0xD61F0220u; /* br x17 */
	return i;
}

static long rwmem_inject2(struct rwmem_inject2_op __user *uop)
{
	struct rwmem_inject2_op op;
	struct task_struct *task, *leader, *t, *chosen = NULL;
	struct mm_struct *mm;
	struct pid *p;
	struct pt_regs *regs;
	unsigned long dlopen_addr, libdl_base, libc_base, va;
	unsigned long save_area, path_va, slot_va, pc_slot;
	unsigned long orig_pc;
	u32 *stub;
	int n, ret = -EINVAL;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;

	p = find_get_pid(op.pid);
	if (!p)
		return -ESRCH;
	leader = get_pid_task(p, PIDTYPE_PID);
	put_pid(p);
	if (!leader)
		return -ESRCH;

	/* 选一个非主线程的睡眠线程注入: 主线程是 ACE 心跳监控对象,
	 * 停主线程会被看门狗 tkill(SIGILL) 杀进程。优先选睡着的线程,
	 * 它本来就不在跑, 短暂 SIGSTOP 对游戏无感。 */
	rcu_read_lock();
	for_each_thread(leader, t) {
		if (t->pid == t->tgid)
			continue;
		if (READ_ONCE(t->state) & (TASK_INTERRUPTIBLE | TASK_UNINTERRUPTIBLE)) {
			chosen = t;
			break;
		}
	}
	if (!chosen) {
		for_each_thread(leader, t) {
			if (t->pid != t->tgid) {
				chosen = t;
				break;
			}
		}
	}
	if (chosen) {
		get_task_struct(chosen);
		put_task_struct(leader);
		task = chosen;
	} else {
		task = leader;
	}
	rcu_read_unlock();

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -EINVAL;
	}

	libdl_base = rw_vma_base_named(mm, "libdl.so");
	libc_base = rw_vma_base_named(mm, "libc.so");
	if (!libdl_base) {
		mmput(mm); put_task_struct(task);
		return -EIO;
	}
	dlopen_addr = libdl_base + op.dlopen_off;

	/* 远程映射一块 RWX 放 stub + 数据 */
	va = rw_find_free_va(mm);
	if (!rw_map_remote(mm, va)) {
		mmput(mm); put_task_struct(task);
		return -ENOMEM;
	}
	rw_record_va(va);

	save_area = va + 0x400;   /* stub 代码区后: 寄存器保存区 */
	path_va   = va + 0x600;
	slot_va   = va + 0x700;   /* dlopen 指针 */
	pc_slot   = va + 0x710;   /* 原始 PC (中断点, 无 PAC 签名) */

	/* 写 stub */
	{
		u32 code[128] = {0};
		int cnt = rw_build_stub(code, save_area, path_va, slot_va, pc_slot);
		unsigned long pa;
		for (n = 0; n < cnt; n++) {
			u32 word = code[n];
			int b;
			for (b = 0; b < 4; b++) {
				pa = rw_translate(mm, va + n * 4 + b);
				if (!pa) { ret = -EIO; goto out; }
				if (rw_write_phys(pa, (const char *)&word + b, 1) != 1)
					{ ret = -EIO; goto out; }
			}
		}
	}
	/* 写 path */
	{
		size_t len = strnlen(op.path, sizeof(op.path) - 1) + 1;
		unsigned long pa;
		int i;
		for (i = 0; i < (int)len; i++) {
			pa = rw_translate(mm, path_va + i);
			if (!pa) { ret = -EIO; goto out; }
			if (rw_write_phys(pa, (const char *)&op.path[i], 1) != 1)
				{ ret = -EIO; goto out; }
		}
	}
	/* 写 dlopen 指针 */
	{
		unsigned long pa = rw_translate(mm, slot_va);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&dlopen_addr, 8) != 8)
			{ ret = -EIO; goto out; }
	}

	/* 刷用户代码页缓存 (不刷会执行到旧缓存) */
	rw_flush_user_icode(mm, va, 0x800);

	/* 停线程, 读原始 PC 写入 stub 数据区, 再改 PC 到 stub, 继续 */
	regs = task_pt_regs(task);
	if (!regs) { ret = -EIO; goto out; }

	send_sig(SIGSTOP, task, 0);
	/* 微秒级等待线程真正停下 (最多 5ms), 不再固定睡 50ms */
	for (n = 0; n < 5000; n++) {
		if (task_is_stopped(task) || task_is_traced(task))
			break;
		udelay(1);
	}

	orig_pc = regs->pc;   /* 中断点 (无 PAC 签名), 回跳目标 */
	{
		unsigned long pa = rw_translate(mm, pc_slot);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&orig_pc, 8) != 8)
			{ ret = -EIO; goto out; }
	}

	regs->pc = va;   /* stub 入口 */

	send_sig(SIGCONT, task, 0);
	ret = 0;
out:
	mmput(mm);
	put_task_struct(task);
	return ret;
}

/* GOT 劫持注入: 全程不 SIGSTOP, 不碰任何线程 PC。
 * 打一个热函数的 GOT 槽指向远程蹦床, 游戏自然调用时执行一次 dlopen,
 * 之后尾跳回原函数。对线程状态零扰动, ACE 看门狗无感。 */
static long rwmem_got_inject(struct rwmem_got_op __user *uop)
{
	struct rwmem_got_op op;
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *p;
	unsigned long libdl_base, dlopen_addr, va;
	unsigned long path_va, slot_va, orig_slot, flag_slot, heal_slot;
	unsigned long pa;
	u32 code[160] = {0};
	int n, cnt, ret = -EINVAL;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;

	p = find_get_pid(op.pid);
	if (!p)
		return -ESRCH;
	task = get_pid_task(p, PIDTYPE_PID);
	put_pid(p);
	if (!task)
		return -ESRCH;

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -EINVAL;
	}

	libdl_base = rw_vma_base_named(mm, "libdl.so");
	if (!libdl_base) {
		mmput(mm); put_task_struct(task);
		return -EIO;
	}
	dlopen_addr = libdl_base + op.dlopen_off;

	va = rw_find_free_va(mm);
	if (!rw_map_remote(mm, va)) {
		mmput(mm); put_task_struct(task);
		return -ENOMEM;
	}
	rw_record_va(va);

	path_va   = va + 0x600;
	slot_va   = va + 0x700;   /* dlopen 指针 */
	orig_slot = va + 0x710;   /* 原函数指针 */
	flag_slot = va + 0x718;   /* done 标志 */
	heal_slot = va + 0x720;   /* 自愈数据: [slot_va][orig_va] */

	cnt = rw_build_got_stub(code, path_va, slot_va, orig_slot, flag_slot, heal_slot);
	for (n = 0; n < cnt; n++) {
		u32 word = code[n];
		int b;
		for (b = 0; b < 4; b++) {
			pa = rw_translate(mm, va + n * 4 + b);
			if (!pa) { ret = -EIO; goto out; }
			if (rw_write_phys(pa, (const char *)&word + b, 1) != 1)
				{ ret = -EIO; goto out; }
		}
	}

	/* path */
	{
		size_t len = strnlen(op.path, sizeof(op.path) - 1) + 1;
		int i;
		for (i = 0; i < (int)len; i++) {
			pa = rw_translate(mm, path_va + i);
			if (!pa) { ret = -EIO; goto out; }
			if (rw_write_phys(pa, (const char *)&op.path[i], 1) != 1)
				{ ret = -EIO; goto out; }
		}
	}
	/* dlopen 指针 / 原函数 / flag=0 */
	{
		u64 v = dlopen_addr;
		pa = rw_translate(mm, slot_va);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&v, 8) != 8) { ret = -EIO; goto out; }
	}
	{
		u64 v = op.orig_va;
		pa = rw_translate(mm, orig_slot);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&v, 8) != 8) { ret = -EIO; goto out; }
	}
	{
		u32 v = 0;
		pa = rw_translate(mm, flag_slot);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&v, 4) != 4) { ret = -EIO; goto out; }
	}
	/* 自愈数据: heal_slot = [slot_va][orig_va], 蹦床 dlopen 后 prctl 触发恢复 */
	{
		u64 v[2] = { op.slot_va, op.orig_va };
		pa = rw_translate(mm, heal_slot);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)v, 16) != 16) { ret = -EIO; goto out; }
	}

	/* 代码页刷 dcache/icache (GOT 数据写走普通缓存, 无需额外 flush) */
	rw_flush_user_icode(mm, va, 0x800);

	/* 打 GOT 槽: 数据写, 无 SIGSTOP, 无 PC 劫持。
	 * 关键: 先 FOLL_WRITE fault-in 强制 COW, 否则物理写会写穿共享
	 * file-backed GOT 页, 把同一系统库的其它进程(如 system_server)一起改掉 */
	{
		u64 v = va;
		rw_fault_page(mm, op.slot_va);
		pa = rw_translate(mm, op.slot_va);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&v, 8) != 8) { ret = -EIO; goto out; }
	}

	ret = 0;
out:
	mmput(mm);
	put_task_struct(task);
	return ret;
}

/* PRCTL_STUB 自定义 stub inline hook: 内核分配远程 RWX 页, 写入用户态传入
 * 的 stub 机器码, 再把 hook_va 函数头 16 字节 patch 成 ldr x16,#8; br x16;
 * .quad stub_va。零 dlopen、零 ptrace、零 VMA(maps 不可见)。 */
#define PRCTL_STUB 0x4D535455ULL  /* "MSTU" */

static long rwmem_stub_hook(struct rwmem_stub_op __user *uop)
{
	struct rwmem_stub_op op;
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *p;
	unsigned long va;
	unsigned long pa;
	u32 patch[4];
	int i, ret = -EINVAL;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;
	if (!op.stub_len || op.stub_len > sizeof(op.stub) || (op.stub_len & 3))
		return -EINVAL;

	p = find_get_pid(op.pid);
	if (!p)
		return -ESRCH;
	task = get_pid_task(p, PIDTYPE_PID);
	put_pid(p);
	if (!task)
		return -ESRCH;

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -EINVAL;
	}

	if (op.stub_va == 0) {
		va = rw_find_free_va(mm);
		if (!va || !rw_map_remote(mm, va)) {
			mmput(mm); put_task_struct(task);
			return -ENOMEM;
		}
		rw_record_va(va);
	} else {
		va = op.stub_va;
	}

	/* 写 stub 机器码到远程 RWX 页 */
	for (i = 0; i < (int)op.stub_len; i++) {
		pa = rw_translate(mm, va + i);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)&op.stub[i], 1) != 1)
			{ ret = -EIO; goto out; }
	}

	/* patch 函数头 16 字节: ldr x16,#8; br x16; .quad va */
	patch[0] = 0x58000050u;  /* ldr x16, #8 */
	patch[1] = 0xD61F0200u;  /* br x16 */
	patch[2] = (u32)(va & 0xFFFFFFFFu);
	patch[3] = (u32)(va >> 32);
	rw_fault_page(mm, op.hook_va);
	for (i = 0; i < 16; i++) {
		pa = rw_translate(mm, op.hook_va + i);
		if (!pa) { ret = -EIO; goto out; }
		if (rw_write_phys(pa, (const char *)patch + i, 1) != 1)
			{ ret = -EIO; goto out; }
	}

	rw_flush_user_icode(mm, va, 0x1000);
	rw_flush_user_icode(mm, op.hook_va, 0x20);

	/* 回填 stub_va 给用户态 */
	if (copy_to_user(&uop->stub_va, &va, sizeof(va))) {
		ret = -EFAULT;
		goto out;
	}
	ret = 0;
out:
	mmput(mm);
	put_task_struct(task);
	return ret;
}

/* ---- ACE 上报通道拦截 (长期稳定项) ----
 * ACE 走内联 svc 也必经 sys_call_table, 故内核层挂钩必中。
 * 恢复时物理写回原表项, 不留钩子。 */
#define PRCTL_REPORT_BLOCK   0x4D525042ULL  /* "MRPB" */
#define PRCTL_REPORT_UNBLOCK 0x4D525055ULL  /* "MRPU" */

struct rw_block_op {
	pid_t pid;
	u32 ips[16];        /* 网络字节序 IPv4 */
	int count;
	u64 key;
};

static pid_t rw_block_pid;
static u32 rw_block_ips[16];
static int rw_block_ip_count;
static syscall_fn_t rw_orig_connect;
static syscall_fn_t rw_orig_sendto;
static syscall_fn_t rw_orig_sendmsg;
static DEFINE_SPINLOCK(rw_block_lock);

static bool rw_ip_blocked(u32 saddr)
{
	int i;
	for (i = 0; i < rw_block_ip_count; i++)
		if (rw_block_ips[i] == saddr)
			return true;
	return false;
}

static bool rw_sockaddr_blocked(const void __user *uaddr, int addrlen)
{
	struct sockaddr_in sin;

	if (!uaddr || addrlen < (int)sizeof(sin))
		return false;
	if (copy_from_user(&sin, uaddr, sizeof(sin)))
		return false;
	if (sin.sin_family != AF_INET)
		return false;
	return rw_ip_blocked(sin.sin_addr.s_addr);
}

static bool rw_block_active(void)
{
	return rw_block_pid != 0 && current->tgid == rw_block_pid &&
	       rw_block_ip_count > 0;
}

static long rw_hook_connect(const struct pt_regs *regs)
{
	struct sockaddr __user *addr = (struct sockaddr __user *)regs->regs[1];
	int addrlen = (int)regs->regs[2];
	struct sockaddr_in sin;

	if (rw_block_active() && rw_sockaddr_blocked(addr, addrlen))
		return -ECONNREFUSED;
	if (addr && !copy_from_user(&sin, addr, sizeof(sin)) &&
	    sin.sin_family == AF_INET)
		rw_diag_net_connect(sin.sin_addr.s_addr, (u16)sin.sin_port); /* port 网络序 */
	return rw_orig_connect(regs);
}

static long rw_hook_sendto(const struct pt_regs *regs)
{
	struct sockaddr __user *addr = (struct sockaddr __user *)regs->regs[4];
	int addrlen = (int)regs->regs[5];
	size_t len = (size_t)regs->regs[2];

	if (rw_block_active() && rw_sockaddr_blocked(addr, addrlen))
		return -ECONNREFUSED;
	rw_diag_net_send(len);
	return rw_orig_sendto(regs);
}

static long rw_hook_sendmsg(const struct pt_regs *regs)
{
	struct user_msghdr msg;
	void __user *uaddr = (void __user *)regs->regs[1];

	/* 只记录调用与 namelen，拦截逻辑同 sendto 后续补 */
	if (rw_diag_on && (rw_diag_pid == 0 || current->tgid == rw_diag_pid) &&
	    uaddr && !copy_from_user(&msg, uaddr, sizeof(msg)))
		rw_diag_add(0xE000000Au, (u32)msg.msg_namelen, (u32)msg.msg_iovlen, 0, 0);
	return rw_orig_sendmsg(regs);
}

/* Plan B: 手动遍历内核页表拿 PTE，清只读位绕过 rodata 写保护 */
static pte_t *rw_kernel_pte(unsigned long va)
{
	pgd_t *pgd = pgd_offset_k(va);
	p4d_t *p4d;
	pud_t *pud;
	pmd_t *pmd;

	if (pgd_none(*pgd) || pgd_bad(*pgd))
		return NULL;
	p4d = p4d_offset(pgd, va);
	if (p4d_none(*p4d) || p4d_bad(*p4d))
		return NULL;
	pud = pud_offset(p4d, va);
	if (pud_none(*pud) || pud_bad(*pud))
		return NULL;
	pmd = pmd_offset(pud, va);
	if (pmd_none(*pmd) || pmd_bad(*pmd))
		return NULL;
	return pte_offset_kernel(pmd, va);
}

static void rw_kernel_page_wrprotect(unsigned long va, bool writable)
{
	pte_t *pte = rw_kernel_pte(va);

	if (!pte)
		return;
	set_pte(pte, writable ? pte_mkwrite(*pte) : pte_wrprotect(*pte));
	flush_tlb_kernel_range(va, va + PAGE_SIZE);
}

static void rw_patch_syscall(int nr, syscall_fn_t fn, syscall_fn_t *save)
{
	unsigned long addr = (unsigned long)&sys_call_table[nr];

	if (!*save)
		*save = sys_call_table[nr];
	rw_kernel_page_wrprotect(addr & PAGE_MASK, true);
	((syscall_fn_t *)sys_call_table)[nr] = fn;
	barrier();
	rw_kernel_page_wrprotect(addr & PAGE_MASK, false);
}

static void rw_restore_syscall(int nr, syscall_fn_t save)
{
	unsigned long addr;

	if (!save)
		return;
	addr = (unsigned long)&sys_call_table[nr];
	rw_kernel_page_wrprotect(addr & PAGE_MASK, true);
	((syscall_fn_t *)sys_call_table)[nr] = save;
	barrier();
	rw_kernel_page_wrprotect(addr & PAGE_MASK, false);
}

static long rwmem_report_block(struct rw_block_op __user *uop)
{
	struct rw_block_op op;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;
	if (op.count < 0 || op.count > 16)
		return -EINVAL;

	spin_lock(&rw_block_lock);
	rw_block_pid = op.pid;
	rw_block_ip_count = op.count;
	memcpy(rw_block_ips, op.ips, sizeof(u32) * op.count);
	spin_unlock(&rw_block_lock);

	rw_patch_syscall(__NR_connect, rw_hook_connect, &rw_orig_connect);
	rw_patch_syscall(__NR_sendto, rw_hook_sendto, &rw_orig_sendto);
	rw_patch_syscall(__NR_sendmsg, rw_hook_sendmsg, &rw_orig_sendmsg);
	return 0;
}

static long rwmem_report_unblock(void)
{
	spin_lock(&rw_block_lock);
	rw_block_pid = 0;
	rw_block_ip_count = 0;
	spin_unlock(&rw_block_lock);

	rw_restore_syscall(__NR_connect, rw_orig_connect);
	rw_restore_syscall(__NR_sendto, rw_orig_sendto);
	rw_restore_syscall(__NR_sendmsg, rw_orig_sendmsg);
	rw_orig_connect = NULL;
	rw_orig_sendto = NULL;
	rw_orig_sendmsg = NULL;
	return 0;
}

/* ---- 影子页双映射 (长期稳定项) ----
 * 寄生 so 改 GOT 前注册保护范围, 内核把范围内各页复制成"干净副本"。
 * 外部读路径 (process_vm_readv / /proc/pid/mem) 命中范围时改读干净副本,
 * 于是 ACE 外读看到原值, 进程内执行仍用改过的 GOT。 */
#define PRCTL_SHADOW 0x4D534800ULL

struct rw_shadow_op {
	pid_t pid;
	unsigned long start;
	unsigned long end;
	u64 key;
};

struct rw_shadow_range {
	struct list_head list;
	struct mm_struct *mm;
	unsigned long start, end;
	int npages;
	struct page **pages;   /* 干净副本, 每页一块 */
};

static LIST_HEAD(rw_shadow_list);
static DEFINE_SPINLOCK(rw_shadow_lock);

static long rwmem_shadow(struct rw_shadow_op __user *uop)
{
	struct rw_shadow_op op;
	struct rw_shadow_range *r = NULL;
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *p;
	unsigned long va;
	int i, npages;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;
	if (op.start >= op.end || (op.end - op.start) > (16UL << 20))
		return -EINVAL;

	p = find_get_pid(op.pid);
	if (!p)
		return -ESRCH;
	task = get_pid_task(p, PIDTYPE_PID);
	put_pid(p);
	if (!task)
		return -ESRCH;
	mm = get_task_mm(task);
	put_task_struct(task);
	if (!mm)
		return -ESRCH;

	va = op.start & PAGE_MASK;
	npages = (int)((PAGE_ALIGN(op.end) - va) / PAGE_SIZE);
	r = kmalloc(sizeof(*r), GFP_KERNEL);
	if (!r) { mmput(mm); return -ENOMEM; }
	r->pages = kmalloc_array(npages, sizeof(struct page *), GFP_KERNEL);
	if (!r->pages) { kfree(r); mmput(mm); return -ENOMEM; }

	INIT_LIST_HEAD(&r->list);
	r->mm = mm;
	r->start = va;
	r->end = PAGE_ALIGN(op.end);
	r->npages = npages;

	for (i = 0; i < npages; i++, va += PAGE_SIZE) {
		phys_addr_t spa = rw_translate(mm, va);
		struct page *clean;
		void *src, *dst;

		if (!spa) {
			int j;
			for (j = 0; j < i; j++) __free_page(r->pages[j]);
			kfree(r->pages); kfree(r); mmput(mm);
			return -EIO;
		}
		clean = alloc_page(GFP_KERNEL);
		if (!clean) {
			int j;
			for (j = 0; j < i; j++) __free_page(r->pages[j]);
			kfree(r->pages); kfree(r); mmput(mm);
			return -ENOMEM;
		}
		{
			struct page *spages[1] = { pfn_to_page(__phys_to_pfn(spa)) };
			struct page *cpages[1] = { clean };
			src = vmap(spages, 1, VM_MAP, PAGE_KERNEL);
			dst = vmap(cpages, 1, VM_MAP, PAGE_KERNEL);
		}
		if (!src || !dst) {
			if (src) vunmap(src);
			if (dst) vunmap(dst);
			__free_page(clean);
			{
				int j;
				for (j = 0; j < i; j++) __free_page(r->pages[j]);
			}
			kfree(r->pages); kfree(r); mmput(mm);
			return -ENOMEM;
		}
		memcpy(dst, src, PAGE_SIZE);
		vunmap(src);
		vunmap(dst);
		r->pages[i] = clean;
	}

	spin_lock(&rw_shadow_lock);
	list_add_tail(&r->list, &rw_shadow_list);
	spin_unlock(&rw_shadow_lock);
	return 0;
}

/* 外部读过滤: 请求范围完全落在某个影子范围内时, 从干净副本整段拷贝,
 * 返回 len; 否则返回 0 (调用方走正常 copy)。 */
long rw_shadow_read(struct mm_struct *mm, unsigned long addr,
		    void __user *buf, size_t len)
{
	struct rw_shadow_range *r;
	long ret = 0;
	unsigned long flags;

	spin_lock_irqsave(&rw_shadow_lock, flags);
	list_for_each_entry(r, &rw_shadow_list, list) {
		if (r->mm != mm)
			continue;
		if (addr < r->start || addr + len > r->end)
			continue;

		/* 完全覆盖: 逐页从干净副本拷 */
		{
			unsigned long off = addr - r->start;
			size_t left = len;

			while (left > 0) {
				int pidx = (int)(off / PAGE_SIZE);
				size_t poff = off % PAGE_SIZE;
				size_t chunk = min_t(size_t, left,
						     PAGE_SIZE - poff);
				struct page *pages[1] = { r->pages[pidx] };
				void *src = vmap(pages, 1, VM_MAP, PAGE_KERNEL);

				if (!src)
					goto out;
				if (copy_to_user(buf, src + poff, chunk)) {
					vunmap(src);
					goto out;
				}
				vunmap(src);
				buf += chunk;
				off += chunk;
				left -= chunk;
			}
			ret = (long)len;
		}
		break;
	}
out:
	spin_unlock_irqrestore(&rw_shadow_lock, flags);
	return ret;
}

static long rwmem_inject(struct rwmem_inject_op __user *uop)
{
	struct rwmem_inject_op op;
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *p;
	struct pt_regs *regs;
	unsigned long dlopen_addr, path_addr, pa;
	int i, ret = -EINVAL;
	size_t len;

	if (copy_from_user(&op, uop, sizeof(op)))
		return -EFAULT;
	if (op.key != RWMEM_KEY)
		return -EINVAL;

	p = find_get_pid(op.pid);
	if (!p)
		return -ESRCH;
	task = get_pid_task(p, PIDTYPE_PID);
	put_pid(p);
	if (!task)
		return -ESRCH;

	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return -EINVAL;
	}

	dlopen_addr = rw_vma_base_named(mm, "libdl.so") + op.dlopen_off;
	if (rw_vma_base_named(mm, "libdl.so") == 0) {
		mmput(mm);
		put_task_struct(task);
		return -EIO;
	}

	regs = task_pt_regs(task);
	if (!regs) {
		mmput(mm);
		put_task_struct(task);
		return -EIO;
	}

	/* 用目标线程栈下方 4KB 放路径字符串, 避免远程 mmap */
	path_addr = (regs->sp - 0x1000) & ~0x7ULL;
	len = strnlen(op.path, sizeof(op.path) - 1) + 1;
	for (i = 0; i < (int)len; i++) {
		pa = rw_translate(mm, path_addr + i);
		if (!pa) {
			ret = -EIO;
			goto out;
		}
		if (rw_write_phys(pa, (const char *)&op.path[i], 1) != 1) {
			ret = -EIO;
			goto out;
		}
	}

	/* 停一个线程, 改现场, 签名 x30, 继续 */
	send_sig(SIGSTOP, task, 0);
	schedule_timeout_uninterruptible(msecs_to_jiffies(50));

	regs->regs[0]  = path_addr;          /* x0 = path */
	regs->regs[1]  = 2;                  /* x1 = RTLD_NOW */
	regs->pc       = dlopen_addr;        /* 直接执行 dlopen */
	regs->regs[30] = rw_sign_user_lr(task, 0); /* 签名后的返回地址 0 */

	send_sig(SIGCONT, task, 0);
	ret = 0;
out:
	mmput(mm);
	put_task_struct(task);
	return ret;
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
	long diag;

	diag = rw_diag_dispatch(option, arg2);
	if (diag != 0)
		return diag;

	if (option == PRCTL_DRAW) {
		int on = (int)arg2;
		rw_draw_on = on ? 1 : 0;
		rw_draw_tick = 0;
		return 0;
	}

	if (option == PRCTL_GET_PID)
		return (long)current->pid;

	if (option == PRCTL_INJECT)
		return rwmem_inject((struct rwmem_inject_op __user *)arg2);

	if (option == PRCTL_INJECT2)
		return rwmem_inject2((struct rwmem_inject2_op __user *)arg2);

	if (option == PRCTL_INJECT3)
		return rwmem_got_inject((struct rwmem_got_op __user *)arg2);

	if (option == PRCTL_STUB)
		return rwmem_stub_hook((struct rwmem_stub_op __user *)arg2);

	if (option == PRCTL_GOT_HEAL) {
		struct { unsigned long addr; unsigned long value; } hop;
		phys_addr_t pa;
		if (copy_from_user(&hop, (void __user *)arg2, sizeof(hop)))
			return -EFAULT;
		pa = rw_translate(current->mm, hop.addr);
		if (!pa)
			return -EFAULT;
		if (rw_write_phys(pa, (const char *)&hop.value, 8) != 8)
			return -EIO;
		return 0;
	}

	if (option == PRCTL_REPORT_BLOCK)
		return rwmem_report_block((struct rw_block_op __user *)arg2);

	if (option == PRCTL_REPORT_UNBLOCK)
		return rwmem_report_unblock();

	if (option == PRCTL_SHADOW)
		return rwmem_shadow((struct rw_shadow_op __user *)arg2);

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

	rw_diag_init();
	return 0;
}
late_initcall(rwmem_builtin_init);
/*
 * rwmem_diag.c — 内核层封号诊断模块（合入 rwmem_builtin 同一驱动）
 *
 * 设计约束（隐藏性第一）：
 *   - 全部数据存内核静态环形缓冲，无文件、无 /proc、无 dmesg、无 fd、无线程
 *   - 网络记录复用 rwmem 已有的 sys_call_table 物理写 hook（connect/sendto），
 *     另增 recvfrom 记录；诊断模式下才挂，PRCTL_DIAG_MODE=0 时物理写回原表项
 *   - 用户态事件（寄生 so）经 prctl 写入，替代 para.log 文件日志
 *   - 封号后一次 PRCTL_DIAG_READ 取全量时间线，单次封号即可定位原因
 *
 * prctl 命令：
 *   PRCTL_DIAG_MODE  0x4D444704  开/关诊断模式（挂/卸 recvfrom 记录 hook）
 *   PRCTL_DIAG_EVENT 0x4D444703  寄生 so 写入行为事件
 *   PRCTL_DIAG_SCAN  0x4D444705  内核自检目标进程 VMA/PTE 暴露面
 *   PRCTL_DIAG_READ  0x4D444701  读环形缓冲到用户
 *   PRCTL_DIAG_CLEAR 0x4D444702  清空环形缓冲
 */

#define PRCTL_DIAG_READ   0x4D444701ULL  /* "MDG1" */
#define PRCTL_DIAG_CLEAR  0x4D444702ULL  /* "MDG2" */
#define PRCTL_DIAG_EVENT  0x4D444703ULL  /* "MDG3" */
#define PRCTL_DIAG_MODE   0x4D444704ULL  /* "MDG4" */
#define PRCTL_DIAG_SCAN   0x4D444705ULL  /* "MDG5" */

/* 事件类型（type 字段） */
#define DIAG_EV_EVENT       0xE0000001u  /* 用户态行为事件, a=子类型 */
#define DIAG_EV_CONNECT     0xE0000002u  /* a=ip(网络序), b=port */
#define DIAG_EV_SEND        0xE0000003u  /* a=len, b=ip */
#define DIAG_EV_RECV        0xE0000004u  /* a=len */
#define DIAG_EV_SCAN_VMA    0xE0000005u  /* a=start>>32 b=start&0xffffffff c=vm_flags */
#define DIAG_EV_SCAN_PTE    0xE0000006u  /* a=va>>32 b=va&0xffffffff c=pte_raw d=prot */
#define DIAG_EV_MARK        0xE0000007u  /* 时间锚点, a=锚点号 */

/* 用户态事件子类型（a 字段，寄生 so 约定） */
#define DIAG_SUB_INJECT_TRY   1
#define DIAG_SUB_INJECT_OK    2
#define DIAG_SUB_CTOR         3
#define DIAG_SUB_HOOK_DONE    4
#define DIAG_SUB_DRAW_FRAME   5   /* 每帧太密，建议每秒一次 */
#define DIAG_SUB_AIM_MOVE     6
#define DIAG_SUB_GAME_LOGIN   7

#define RW_DIAG_RING 512
#define RW_DIAG_REC_SIZE 32

struct rw_diag_rec {
	u64 ts;      /* ktime_get_real_ns() */
	u32 type;
	u32 pid;
	u32 a, b;
	u32 c, d;
};

static struct rw_diag_rec rw_diag_ring[RW_DIAG_RING];
static int rw_diag_head;                 /* 下一条写入位置 */
static pid_t rw_diag_pid;                /* 只记录该 tgid */
static int rw_diag_on;                   /* 诊断模式开关 */
static DEFINE_SPINLOCK(rw_diag_lock);

static syscall_fn_t rw_diag_orig_recvfrom;
static syscall_fn_t rw_diag_orig_sendmsg;

/* ---- 环形缓冲 ---- */
static void rw_diag_add(u32 type, u32 a, u32 b, u32 c, u32 d)
{
	unsigned long flags;
	struct rw_diag_rec *r;

	spin_lock_irqsave(&rw_diag_lock, flags);
	r = &rw_diag_ring[rw_diag_head];
	r->ts  = ktime_get_real_ns();
	r->type = type;
	r->pid  = current->tgid;
	r->a = a; r->b = b; r->c = c; r->d = d;
	rw_diag_head = (rw_diag_head + 1) % RW_DIAG_RING;
	spin_unlock_irqrestore(&rw_diag_lock, flags);
}

/* 由主文件 hook 调用（connect/sendto/recvfrom 上下文） */
void rw_diag_net_connect(u32 ip_be, u16 port)
{
	if (rw_diag_on && (rw_diag_pid == 0 || current->tgid == rw_diag_pid))
		rw_diag_add(DIAG_EV_CONNECT, ip_be, port, 0, 0);
}

void rw_diag_net_send(size_t len)
{
	if (rw_diag_on && (rw_diag_pid == 0 || current->tgid == rw_diag_pid))
		rw_diag_add(DIAG_EV_SEND, (u32)len, 0, 0, 0);
}

void rw_diag_net_recv(size_t len)
{
	if (rw_diag_on && current->tgid == rw_diag_pid)
		rw_diag_add(DIAG_EV_RECV, (u32)len, 0, 0, 0);
}

/* ---- recvfrom 记录 hook（仅诊断模式挂，物理写，用完恢复） ---- */
static long rw_diag_hook_recvfrom(const struct pt_regs *regs)
{
	size_t len = (size_t)regs->regs[2];
	rw_diag_net_recv(len);
	return rw_diag_orig_recvfrom(regs);
}

/* 借用主文件的 rw_patch_syscall / rw_restore_syscall（extern 到主文件） */

static void rw_diag_hooks_on(void)
{
	rw_patch_syscall(__NR_recvfrom, rw_diag_hook_recvfrom, &rw_diag_orig_recvfrom);
}

static void rw_diag_hooks_off(void)
{
	rw_restore_syscall(__NR_recvfrom, rw_diag_orig_recvfrom);
	rw_diag_orig_recvfrom = NULL;
}

/* ---- 用户态事件（寄生 so 经 prctl 写入） ---- */
struct rw_diag_event_op {
	u64 key;
	u32 type;   /* 填 DIAG_EV_EVENT */
	u32 a, b, c, d;
};

/* ---- 诊断模式开关 ---- */
struct rw_diag_mode_op {
	u64 key;
	pid_t pid;
	int on;
};

/* ---- 读缓冲 ---- */
struct rw_diag_read_op {
	u64 key;
	void __user *buf;
	u32 size;   /* 期望读取字节数，<= sizeof(ring) */
};

/* ---- VMA/PTE 自检（内核视角暴露面） ---- */
static void rw_diag_scan_task(pid_t pid)
{
	struct task_struct *task;
	struct mm_struct *mm;
	struct vm_area_struct *vma;
	unsigned long long count = 0;

	task = pid_task(find_get_pid(pid), PIDTYPE_PID);
	if (!task)
		return;
	mm = get_task_mm(task);
	if (!mm) {
		put_task_struct(task);
		return;
	}

	mmap_read_lock(mm);
	for (vma = mm->mmap; vma && count < 128; vma = vma->vm_next, count++) {
		unsigned long start = vma->vm_start;
		unsigned long end = vma->vm_end;
		unsigned long flags = vma->vm_flags;

		/* 记录所有 0x6f00000000 蹦床区段 */
		if ((start >> 32) == 0x6fULL || (end >> 32) == 0x6fULL) {
			rw_diag_add(DIAG_EV_SCAN_VMA,
				    (u32)(start >> 32), (u32)(start & 0xffffffff),
				    (u32)flags, (u32)(end & 0xffffffff));
		}
		/* 记录 RWX 匿名段（ACE 重点扫描对象） */
		if ((flags & VM_EXEC) && (flags & VM_WRITE) && !vma->vm_file) {
			rw_diag_add(DIAG_EV_SCAN_VMA,
				    (u32)(start >> 32), (u32)(start & 0xffffffff),
				    (u32)flags | 0x80000000u, (u32)(end & 0xffffffff));
		}
	}
	mmap_read_unlock(mm);

	mmput(mm);
	put_task_struct(task);

	/* 锚点：扫描完成 */
	rw_diag_add(DIAG_EV_MARK, 0x5CA00001u, (u32)count, 0, 0);
}

/* ---- dispatch（主文件 rwmem_prctl_dispatch 开头调用） ----
 * 返回 1=已处理；0=不是诊断命令；<0=错误码 */
long rw_diag_dispatch(int option, unsigned long arg2)
{
	switch (option) {
	case PRCTL_DIAG_EVENT: {
		struct rw_diag_event_op op;
		if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
			return -EFAULT;
		if (op.key != RWMEM_KEY)
			return -EINVAL;
		rw_diag_add(DIAG_EV_EVENT, op.a, op.b, op.c, op.d);
		return 1;
	}
	case PRCTL_DIAG_MODE: {
		struct rw_diag_mode_op op;
		if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
			return -EFAULT;
		if (op.key != RWMEM_KEY)
			return -EINVAL;
		spin_lock(&rw_diag_lock);
		rw_diag_on = op.on ? 1 : 0;
		rw_diag_pid = op.pid;
		spin_unlock(&rw_diag_lock);
		if (op.on)
			rw_diag_hooks_on();
		else
			rw_diag_hooks_off();
		rw_diag_add(DIAG_EV_MARK, op.on ? 0x4D0DE001u : 0x4D0DE000u,
			    (u32)op.pid, 0, 0);
		return 1;
	}
	case PRCTL_DIAG_SCAN: {
		struct rw_diag_mode_op op;
		if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
			return -EFAULT;
		if (op.key != RWMEM_KEY)
			return -EINVAL;
		rw_diag_scan_task(op.pid);
		return 1;
	}
	case PRCTL_DIAG_READ: {
		struct rw_diag_read_op op;
		u32 n;
		if (copy_from_user(&op, (void __user *)arg2, sizeof(op)))
			return -EFAULT;
		if (op.key != RWMEM_KEY)
			return -EINVAL;
		n = min_t(u32, op.size, sizeof(rw_diag_ring));
		if (copy_to_user(op.buf, rw_diag_ring, n))
			return -EFAULT;
		return n;
	}
	case PRCTL_DIAG_CLEAR: {
		u64 key;
		if (copy_from_user(&key, (void __user *)arg2, sizeof(key)))
			return -EFAULT;
		if (key != RWMEM_KEY)
			return -EINVAL;
		spin_lock(&rw_diag_lock);
		memset(rw_diag_ring, 0, sizeof(rw_diag_ring));
		rw_diag_head = 0;
		spin_unlock(&rw_diag_lock);
		return 1;
	}
	default:
		return 0;
	}
}

void rw_diag_init(void)
{
	spin_lock_init(&rw_diag_lock);
	rw_diag_head = 0;
	rw_diag_on = 0;
	rw_diag_pid = 0;
	memset(rw_diag_ring, 0, sizeof(rw_diag_ring));
}

/* ---- DPU ioctl 记录钩子（内核直绘第一步：抓帧提交命令码） ----
 * res_mgr.c 的 dpu_res_ioctl 开头调用本函数（inject_dpu.py 注入）。
 * 诊断模式开着时，把每次 dpu_res ioctl 的 cmd + arg 前 8 字节写进诊断环形缓冲。
 * 抓一帧后 diag_read dump 即可得到真实命令码与 buffer 结构。 */
#define DIAG_EV_DPU_IOCTL 0xE0000008u

void rw_dpu_ioctl_hook(uint32_t cmd, unsigned long arg)
{
	/* fb 高频 ioctl 路径：不再写诊断环，避免冲掉 dpu_res 注册数据 */
	(void)cmd;
	(void)arg;
}

/* dpu_res 专用：记录 ioctl 的 cmd + arg 前 32 字节（layer 注册格式在此） */
void rw_dpu_res_ioctl_hook(uint32_t cmd, unsigned long arg)
{
	u8 buf[32] = {0};
	u32 w[8] = {0};

	if (!rw_diag_on)
		return;
	if (arg && copy_from_user(buf, (void __user *)arg, sizeof(buf)) == 0)
		memcpy(w, buf, sizeof(w));
	rw_diag_add(0xD1CE0020u, cmd, (u32)arg, w[0], w[1]);
	rw_diag_add(0xD1CE0021u, w[2], w[3], w[4], w[5]);
	rw_diag_add(0xD1CE0022u, w[6], w[7], 0, 0);
}

/* ---- DPU 直绘 v2：DISP_PRESENT 时向 layer dmabuf 画固定红框 ----
 * fb0 的 screen_base 不是扫描输出目标（实测用户态 mmap 画框不可见）。
 * 真实上屏内容 = disp_frame.layer[] 的 dmabuf（DPU 合成扫描）。
 * 所以：copy_from_user 解析 layer 列表 → dma_buf_get → vmap → 画框 → flush。
 * 首版：固定红框 100,200-500,400，只画 ≥1MB 的全屏 layer，每帧重画。
 */
#define DPU_DISP_PRESENT 0x42404411u
#define DPU_DRAW_COLOR   0xFFFF0000u  /* BGRA 红 */
#define DPU_DRAW_X0 100u
#define DPU_DRAW_Y0 200u
#define DPU_DRAW_X1 500u
#define DPU_DRAW_Y1 400u
#define DPU_DRAW_MIN_BUFSZ 0x100000u  /* 只画 ≥1MB 的 layer（全屏内容） */

struct rw_disp_layer {
	s32 share_fd;
	s32 acquired_fence;
	bool is_protected_mode;
};

struct rw_disp_frame_head {
	s32 scene_id;
	u32 cmdlist_id;
	u32 layer_count;
	s32 protected_wch_id;
	struct rw_disp_layer layer[32];
};

static int rw_draw_on = 0; /* v7 只观察不画，确认 layer 格式后再开 */
static u32 rw_draw_tick;

static void rw_kunmap_flush(struct dma_buf *db, unsigned long pg, void *rowbase)
{
	/* 只刷写入页的 D-cache，避免全量 begin/end_cpu_access 的开销 */
	__flush_dcache_area(rowbase, PAGE_SIZE);
	dma_buf_kunmap(db, pg, rowbase);
}

static void rw_draw_box_on_dmabuf(struct dma_buf *db, u32 stride, u32 xres, u32 yres)
{
	u32 x, y, x0, y0, x1, y1, t = 6; /* 描边线宽 6px */
	u32 avail, chunk, n;
	void *rowbase;
	u32 *row;

	if (!db || db->size < (size_t)xres * 4u * 64u)
		return;
	if (stride < xres * 4u)
		return;

	x0 = DPU_DRAW_X0; y0 = DPU_DRAW_Y0;
	x1 = DPU_DRAW_X1; y1 = DPU_DRAW_Y1;
	if (x0 >= xres) x0 = xres - 1;
	if (y0 >= yres) y0 = yres - 1;
	if (x1 > xres) x1 = xres;
	if (y1 > yres) y1 = yres;
	if (x1 <= x0 || y1 <= y0)
		return;
	if ((size_t)(y1 - 1) * stride + (size_t)x1 * 4u > db->size)
		return;

	n = x1 - x0;
	for (y = y0; y < y1; y++) {
		bool edge = (y < y0 + t) || (y + t >= y1);
		if (!edge && y >= y0 + t && y + t < y1) {
			/* 中间行：只画左右竖边 */
			unsigned long off = (unsigned long)y * stride;
			u32 *row;

			rowbase = dma_buf_kmap(db, off >> PAGE_SHIFT);
			if (!rowbase)
				continue;
			row = (u32 *)((u8 *)rowbase + (off & (PAGE_SIZE - 1)));
			for (x = x0; x < x0 + t; x++)
				row[x] = DPU_DRAW_COLOR;
			for (x = (x1 > t ? x1 - t : x0); x < x1; x++)
				row[x] = DPU_DRAW_COLOR;
			rw_kunmap_flush(db, off >> PAGE_SHIFT, rowbase);
			continue;
		}
		/* 上下边：整行画 */
		unsigned long off = (unsigned long)y * stride;
		unsigned long pg = off >> PAGE_SHIFT;
		u32 in = (u32)(off & (PAGE_SIZE - 1));
		u32 done = 0;

		rowbase = dma_buf_kmap(db, pg);
		if (!rowbase)
			continue;
		avail = (PAGE_SIZE - in) / 4;
		row = (u32 *)((u8 *)rowbase + in);
		chunk = n < avail ? n : avail;
		for (x = 0; x < chunk; x++)
			row[x] = DPU_DRAW_COLOR;
		done = chunk;
		if (done < n) {
			rw_kunmap_flush(db, pg, rowbase);
			rowbase = dma_buf_kmap(db, pg + 1);
			if (rowbase) {
				row = (u32 *)rowbase;
				for (x = done; x < n; x++)
					row[x - done] = DPU_DRAW_COLOR;
				rw_kunmap_flush(db, pg + 1, rowbase);
			}
		} else {
			rw_kunmap_flush(db, pg, rowbase);
		}
	}
}

void rw_dpu_present_hook(uint32_t cmd, unsigned long arg, struct fb_info *info)
{
	struct rw_disp_frame_head fh;
	struct dma_buf *db;
	u32 stride, xres, yres;
	u32 i;
	bool drew = false;

	xres = info ? info->var.xres : 1260u;
	yres = info ? info->var.yres : 2720u;
	stride = info ? info->fix.line_length : (xres * 4u);
	if (stride < xres * 4u)
		stride = xres * 4u;

	if (cmd != DPU_DISP_PRESENT) {
		/* 观察模式：记录真实 cmd，确认帧提交命令码 */
		if ((rw_draw_tick++ & 127u) == 0)
			rw_diag_add(DIAG_EV_DPU_IOCTL, cmd, (u32)arg, 0, 0);
		return;
	}
	if (!rw_draw_on)
		return;

	/* 抽帧：每 8 次调用画 1 次（入口+出口各一次，120fps 下 ≈ 7.5Hz 重画，静态框足够） */
	if ((rw_draw_tick++ & 7u) != 0)
		return;

	/* 诊断记录：每 32 次调用一条 */
	if ((rw_draw_tick & 31u) == 0)
		rw_diag_add(DIAG_EV_DPU_IOCTL, cmd, (u32)arg, 0, 0);

	if (!arg)
		return;
	if (copy_from_user(&fh, (void __user *)(uintptr_t)arg, sizeof(fh))) {
		if (rw_draw_tick < 16)
			pr_info("RWDPU copy_from_user fail arg=%lx\n", arg);
		return;
	}
	if (fh.layer_count == 0 || fh.layer_count > 32) {
		if (rw_draw_tick < 16)
			pr_info("RWDPU bad layer_count=%u scene=%d\n", fh.layer_count, fh.scene_id);
		return;
	}

	if ((rw_draw_tick & 31u) == 1)
		rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0001u,
			    fh.scene_id, fh.layer_count, fh.cmdlist_id);

	/* 观察模式：直接 dump 前 8 个 layer 的原始字段，确认 share_fd 真实值 */
	{
		u32 n = fh.layer_count > 8 ? 8 : fh.layer_count;
		for (i = 0; i < (int)n; i++)
			rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0010u + i,
				    (u32)fh.layer[i].share_fd,
				    (u32)fh.layer[i].acquired_fence,
				    (u32)fh.layer[i].is_protected_mode);
	}

	/* 观察模式：dump fb0 物理帧缓冲（可能直接可画，绕过 layer 解析） */
	if (info && (rw_draw_tick & 31u) == 1)
		rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0020u,
			    (u32)info->fix.smem_start,
			    (u32)((u64)info->fix.smem_start >> 32),
			    info->fix.smem_len);
	if (info && (rw_draw_tick & 31u) == 1)
		rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0021u,
			    info->var.xres, info->var.yres,
			    info->fix.line_length);

	if (rw_draw_tick < 16)
		pr_info("RWDPU present scene=%d layers=%u cmdlist=%u arg=%lx\n",
			fh.scene_id, fh.layer_count, fh.cmdlist_id, arg);

	for (i = 0; i < fh.layer_count; i++) {
		s32 fd = fh.layer[i].share_fd;
		if (fd <= 0)
			continue;
		if (fh.layer[i].is_protected_mode)
			continue;
		db = dma_buf_get(fd);
		if (IS_ERR_OR_NULL(db))
			continue;
		/* 无条件 dump 层 size + 前 16 字节（推断真实格式） */
		{
			u8 head[16] = {0};
			void *p0 = dma_buf_kmap(db, 0);
			if (p0) {
				memcpy(head, p0, sizeof(head));
				rw_kunmap_flush(db, 0, p0);
			}
			rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0030u + i,
				    (u32)db->size, *(u32 *)&head[0], *(u32 *)&head[4]);
			rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0040u + i,
				    *(u32 *)&head[8], *(u32 *)&head[12], 0);
		}
		/* 全屏线性 layer：size ≈ xres*yres*4 */
		if (db->size >= (size_t)xres * yres * 4u * 9u / 10u &&
		    db->size <= (size_t)xres * yres * 4u * 13u / 10u) {
			u8 head[32] = {0};
			void *p0 = dma_buf_kmap(db, 0);
			if (p0) {
				memcpy(head, p0, sizeof(head));
				rw_kunmap_flush(db, 0, p0);
			}
			/* 每 8 次 present 记一条（diag 环稳定可见）：size + 前16字节 */
			rw_diag_add(0xD1CE0003u, (u32)db->size,
				    (u32)((u64)db->size >> 32),
				    *(u32 *)&head[0], *(u32 *)&head[4]);
			rw_diag_add(0xD1CE0005u, *(u32 *)&head[8], *(u32 *)&head[12],
				    stride, xres);
			if (rw_draw_on) {
				/* 观察模式：只记录层信息，不写像素（格式未确认前不盲画） */
				drew = true;
			}
		} else {
			rw_diag_add(0xD1CE0004u, (u32)db->size,
				    (u32)((u64)db->size >> 32), xres, yres);
		}
		dma_buf_put(db);
	}

	if (drew && (rw_draw_tick & 31u) == 2)
		rw_diag_add(DIAG_EV_DPU_IOCTL, 0xD1CE0002u, 1, 0, 0);
	wmb();
}

/* ---- 通用 ioctl 记录钩子（抓每帧提交路径） ----
 * fs/ioctl.c 的 do_vfs_ioctl 开头调用（inject_ioctl.py 注入）。
 * 记录 cmd + 设备名前 4 字节 + arg 前 8 字节，定位真实帧提交设备与命令码。 */
#define DIAG_EV_IOCTL 0xE0000009u

void rw_ioctl_hook(struct file *filp, unsigned int cmd, unsigned long arg)
{
	u8 buf[8] = {0};
	u32 a = 0, b = 0, n0 = 0;

	if (!rw_diag_on)
		return;
	if (arg && copy_from_user(buf, (void __user *)arg, sizeof(buf)) == 0) {
		memcpy(&a, buf, 4);
		memcpy(&b, buf + 4, 4);
	}
	if (filp && filp->f_path.dentry && filp->f_path.dentry->d_name.name)
		memcpy(&n0, filp->f_path.dentry->d_name.name, 4);
	rw_diag_add(DIAG_EV_IOCTL, cmd, n0, a, b);
}