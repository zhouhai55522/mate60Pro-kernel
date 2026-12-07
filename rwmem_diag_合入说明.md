# rwmem_diag 合入说明（内核层封号诊断）

`rwmem_diag.c` 与 `rwmem_builtin.c` 编译进同一内核镜像，无模块、无 /dev、无文件。

## 合入 rwmem_builtin.c 的 5 个改动点

### 1) 顶部声明（放在 RWMEM_KEY 定义之后）
```c
extern long rw_diag_dispatch(int option, unsigned long arg2);
extern void rw_diag_init(void);
extern void rw_diag_net_connect(u32 ip_be, u16 port);
extern void rw_diag_net_send(size_t len);
```

### 2) `rw_hook_connect` 记录目标（返回前加一行）
```c
static long rw_hook_connect(const struct pt_regs *regs)
{
	struct sockaddr __user *addr = (struct sockaddr __user *)regs->regs[1];
	int addrlen = (int)regs->regs[2];
	struct sockaddr_in sin;

	if (rw_block_active() && rw_sockaddr_blocked(addr, addrlen))
		return -ECONNREFUSED;
	if (!copy_from_user(&sin, addr, sizeof(sin)) && sin.sin_family == AF_INET)
		rw_diag_net_connect(sin.sin_addr.s_addr, ntohs(sin.sin_port));
	return rw_orig_connect(regs);
}
```

### 3) `rw_hook_sendto` 记录发送长度（同样加一行）
```c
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
```

### 4) `rwmem_prctl_dispatch` 开头先交给诊断模块
```c
long rwmem_prctl_dispatch(int option, unsigned long arg2)
{
	long d;

	d = rw_diag_dispatch(option, arg2);
	if (d != 0)
		return (d < 0) ? d : d;   /* 1=已处理返回1；负=错误 */
	/* ...原有逻辑不动... */
}
```
（已处理时直接 `return 1`；错误直接 `return d`。）

### 5) `rwmem_builtin_init` 里初始化
```c
	rw_diag_init();
```

### 编译
- 内建 obj-y：把 `rwmem_diag.o` 加进原 `rwmem_builtin.o` 所在 obj-y 行。
- 不需要 EXPORT_SYMBOL，extern 在同驱动内解析。

## 用户态调用（寄生 so / 注入器）

```c
// 行为事件写入（替代 para.log 文件日志）
struct { u64 key; u32 type, a, b, c, d; } ev = {
    .key = 0x52574d454d5f4b59ULL,
    .type = 0xE0000001u,
    .a = 2 /* DIAG_SUB_INJECT_OK */,
};
syscall(__NR_prctl, 0x4D444703, &ev);

// 开诊断模式（挂 recvfrom 记录）
struct { u64 key; pid_t pid; int on; } m = {
    .key = 0x52574d454d5f4b59ULL, .pid = PID, .on = 1 };
syscall(__NR_prctl, 0x4D444704, &m);

// 内核自检 VMA/PTE
struct { u64 key; pid_t pid; int on; } s = {
    .key = 0x52574d454d5f4b59ULL, .pid = PID };
syscall(__NR_prctl, 0x4D444705, &s);

// 读全量时间线（512 * 32B = 16KB）
struct { u64 key; void *buf; u32 size; } r = {
    .key = 0x52574d454d5f4b59ULL, .buf = ring, .size = 512 * 32 };
syscall(__NR_prctl, 0x4D444701, &r);

// 清空
u64 k = 0x52574d454d5f4b59ULL;
syscall(__NR_prctl, 0x4D444702, &k);
```

## 封号后定位流程（单次封号即可）
1. `PRCTL_DIAG_READ` 拉环形缓冲（注入器或独立小程序，root 跑）。
2. 按 `ts` 排序找最后 30 秒：
   - `DIAG_EV_EVENT` 序列 = 行为时间线（哪次注入/绘制/自瞄后出事）
   - `DIAG_EV_CONNECT/SEND/RECV` = 上报时间线（哪个 IP、多大包、何时）
   - `DIAG_EV_SCAN_*` = 内核视角暴露面（6f 区段 / RWX 匿名段）
3. 交叉规则：
   - 上报紧跟某事件 <2s → 该事件触发检测
   - 上报无事件对应 → 静默暴露（VMA/maps），看 SCAN
   - 最后 RECV 后客户端弹封禁 → 该 RECV 是判罚下发，反推其前最后一次 SEND 为肇事报告
