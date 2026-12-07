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
	if (rw_diag_on && current->tgid == rw_diag_pid)
		rw_diag_add(DIAG_EV_CONNECT, ip_be, port, 0, 0);
}

void rw_diag_net_send(size_t len)
{
	if (rw_diag_on && current->tgid == rw_diag_pid)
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
extern void rw_patch_syscall(int nr, syscall_fn_t fn, syscall_fn_t *save);
extern void rw_restore_syscall(int nr, syscall_fn_t save);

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
