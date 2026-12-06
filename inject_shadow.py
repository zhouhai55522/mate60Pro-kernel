#!/usr/bin/env python3
# inject_shadow.py — 影子页读过滤注入 (fs/proc/base.c mem_rw)
# 外部经 /proc/pid/mem 读游戏内存时, 命中影子范围改读干净副本。
from pathlib import Path

p = Path("fs/proc/base.c")
s = p.read_text(encoding="utf-8")

if "rw_shadow_read" in s:
    print("shadow hook already present")
    raise SystemExit(0)

decl = "extern long rw_shadow_read(struct mm_struct *mm, unsigned long addr,\n\t\t\tvoid __user *buf, size_t len);\n\nstatic ssize_t mem_rw("
if "static ssize_t mem_rw(" not in s:
    raise SystemExit("mem_rw anchor not found")
s = s.replace("static ssize_t mem_rw(", decl, 1)

old = """		if (!write && copy_to_user(buf, page, this_len)) {
			copied = -EFAULT;
			break;
		}
"""
new = """		if (!write &&
		    rw_shadow_read(mm, addr, buf, this_len) <= 0 &&
		    copy_to_user(buf, page, this_len)) {
			copied = -EFAULT;
			break;
		}
"""
if old not in s:
    raise SystemExit("mem_rw copy anchor not found")
s = s.replace(old, new, 1)
p.write_text(s, encoding="utf-8")
print("shadow read filter injected into mem_rw")
