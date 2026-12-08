#!/usr/bin/env python3
"""inject_ioctl.py — 把 rw_ioctl_hook 注入 do_vfs_ioctl 开头。
在内核源码树(allen)里运行: python3 inject_ioctl.py
"""
from pathlib import Path

p = Path("fs/ioctl.c")
s = p.read_text(encoding="utf-8")

if "rw_ioctl_hook" in s:
    print("ioctl hook already present")
    raise SystemExit(0)

anchor = "static int do_vfs_ioctl(struct file *filp, unsigned int fd,\n\t\t\t unsigned int cmd, unsigned long arg)"
if anchor not in s:
    # 兼容其他排版
    anchor = "static int do_vfs_ioctl(struct file *filp, unsigned int fd,\n\t\t\tunsigned int cmd, unsigned long arg)"
if anchor not in s:
    raise SystemExit("do_vfs_ioctl anchor not found")

idx = s.index(anchor)
brace = s.index("{", idx)
new = s[:brace+1] + """

#ifdef CONFIG_HUAWEI_TS_TOUCH_AUX
	{
		extern void rw_ioctl_hook(struct file *filp, unsigned int cmd, unsigned long arg);
		rw_ioctl_hook(filp, cmd, arg);
	}
#endif
""" + s[brace+1:]

p.write_text(new, encoding="utf-8")
print("ioctl hook inserted into do_vfs_ioctl")
