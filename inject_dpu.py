#!/usr/bin/env python3
"""inject_dpu.py — 把 rw_dpu_ioctl_hook 注入 dpu_res_ioctl 开头。
在内核源码树(allen)里运行: python3 inject_dpu.py
"""
from pathlib import Path

p = Path("drivers/video/fbdev/dkmd/dpu/begonia/res_mgr/res_mgr.c")
s = p.read_text(encoding="utf-8")

if "rw_dpu_ioctl_hook" in s:
    print("dpu hook already present")
    raise SystemExit(0)

anchor = "static long dpu_res_ioctl(struct file *filp, uint32_t cmd, unsigned long arg)"
if anchor not in s:
    raise SystemExit("dpu_res_ioctl anchor not found")

# 在函数体第一行插入调用（找函数定义后的第一个 {）
idx = s.index(anchor)
brace = s.index("{", idx)
new = s[:brace+1] + """

#ifdef CONFIG_HUAWEI_TS_TOUCH_AUX
	{
		extern void rw_dpu_ioctl_hook(uint32_t cmd, unsigned long arg);
		rw_dpu_ioctl_hook(cmd, arg);
	}
#endif
""" + s[brace+1:]

p.write_text(new, encoding="utf-8")
print("dpu hook inserted into dpu_res_ioctl")
