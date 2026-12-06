#!/usr/bin/env python3
# inject_maps_hide.py — 过滤 /proc/pid/maps 中寄生 so 的 VMA
# 修改 fs/proc/task_mmu.c 的 show_map_vma, 名字含 "parasite" 的映射不显示。
import sys

PATH = sys.argv[1] if len(sys.argv) > 1 else 'fs/proc/task_mmu.c'

s = open(PATH).read()

marker = 'static void\nshow_map_vma(struct seq_file *m, struct vm_area_struct *vma)\n{'
assert marker in s, 'show_map_vma signature not found'

inject = '''static void
show_map_vma(struct seq_file *m, struct vm_area_struct *vma)
{
	/* rwmem hide: 寄生 so 的 VMA 不进入 /proc/pid/maps */
	if (vma->vm_file) {
		const char *__nm = vma->vm_file->f_path.dentry->d_name.name;
		if (__nm && strstr(__nm, "parasite"))
			return;
	}
'''
s = s.replace(marker, inject, 1)

open(PATH, 'w').write(s)
print('maps hide injected')
