#!/usr/bin/env python3
"""Hide rwmem driver symbols from /proc/kallsyms and disguise UTS as stock 5.10.43."""
from pathlib import Path

# 1) kallsyms s_show(): drop rwmem lines
p = Path("kernel/kallsyms.c")
s = p.read_text(encoding="utf-8")
if "strstr(iter->name, \"rwmem\")" not in s:
    anchor = "if (!iter->name[0])\n\t\treturn 0;"
    block = anchor + """

#ifdef CONFIG_HUAWEI_TS_TOUCH_AUX
	if (strstr(iter->name, "rwmem") || strstr(iter->name, "prctl_dispatch") ||
	    strstr(iter->name, "rw_touch") || strstr(iter->name, "rw_vdev") ||
	    strstr(iter->name, "rw_x_max") || strstr(iter->name, "rw_y_max") ||
	    strstr(iter->name, "rw_translate") || strstr(iter->name, "rw_read") ||
	    strstr(iter->name, "rw_write"))
		return 0;
#endif
"""
    if anchor not in s:
        raise SystemExit("kallsyms s_show anchor not found")
    s = s.replace(anchor, block, 1)
    p.write_text(s, encoding="utf-8")
    print("kallsyms filter inserted")
else:
    print("kallsyms filter already present")

# 2) init/version.c: disguise init_uts_ns + hardcode banners as stock
p = Path("init/version.c")
s = p.read_text(encoding="utf-8")
if "HarmonyOS@localhost" not in s:
    s = s.replace(
        '.nodename\t= UTS_NODENAME,',
        '.nodename\t= "localhost",')
    s = s.replace(
        '.release\t= UTS_RELEASE,',
        '.release\t= "5.10.43",')
    s = s.replace(
        '.version\t= UTS_VERSION,',
        '.version\t= "#1 SMP PREEMPT Tue Oct 20 15:21:37 CST 2026",')

    old_banner = ('const char linux_banner[] =\n'
                  '\t"Linux version " UTS_RELEASE " (" LINUX_COMPILE_BY "@"\n'
                  '\tLINUX_COMPILE_HOST ") (" LINUX_COMPILER ") " UTS_VERSION "\\n";')
    new_banner = ('const char linux_banner[] =\n'
                  '\t"Linux version 5.10.43 (HarmonyOS@localhost) (BiSheng Mobile CPU STD 202.0.0.B043 clang 15.0.4) #1 SMP PREEMPT Tue Oct 20 15:21:37 CST 2026\\n";')
    if old_banner not in s:
        raise SystemExit("linux_banner anchor not found")
    s = s.replace(old_banner, new_banner, 1)

    old_proc = ('const char linux_proc_banner[] =\n'
                '\t"%s version %s"\n'
                '\t" (" LINUX_COMPILE_BY "@" LINUX_COMPILE_HOST ")"\n'
                '\t" (" LINUX_COMPILER ") %s\\n";')
    new_proc = ('const char linux_proc_banner[] =\n'
                '\t"%s version %s"\n'
                '\t" (HarmonyOS@localhost)"\n'
                '\t" (BiSheng Mobile CPU STD 202.0.0.B043 clang 15.0.4) %s\\n";')
    if old_proc not in s:
        raise SystemExit("linux_proc_banner anchor not found")
    s = s.replace(old_proc, new_proc, 1)

    p.write_text(s, encoding="utf-8")
    print("UTS + banner disguise inserted")
else:
    print("UTS + banner disguise already present")

# 3) scripts/mkcompile_h: force LINUX_COMPILER to the stock BiSheng string
p = Path("scripts/mkcompile_h")
s = p.read_text(encoding="utf-8")
if "BiSheng Mobile CPU STD" not in s:
    old = "printf '#define LINUX_COMPILER \"%s\"\\n' \"$CC_VERSION, $LD_VERSION\""
    new = "printf '#define LINUX_COMPILER \"%s\"\\n' \"BiSheng Mobile CPU STD 202.0.0.B043 clang 15.0.4\""
    if old not in s:
        raise SystemExit("mkcompile_h LINUX_COMPILER anchor not found")
    s = s.replace(old, new, 1)
    p.write_text(s, encoding="utf-8")
    print("LINUX_COMPILER disguise inserted")
else:
    print("LINUX_COMPILER disguise already present")

print("hide inject done")
