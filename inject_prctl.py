#!/usr/bin/env python3
from pathlib import Path

p = Path("kernel/sys.c")
s = p.read_text(encoding="utf-8")

if "rwmem_prctl_dispatch" in s:
    print("prctl hook already present")
    raise SystemExit(0)

marker = "SYSCALL_DEFINE5(prctl"
idx = s.index(marker)
brace = s.index("{", idx)

hook = """
#ifdef CONFIG_RWMEM_BUILTIN
	{
		extern long rwmem_prctl_dispatch(int option, unsigned long arg2);
		long __rwmem_ret = rwmem_prctl_dispatch(option, arg2);
		if (__rwmem_ret != -ENOSYS)
			return __rwmem_ret;
	}
#endif
"""

s = s[:brace + 1] + hook + s[brace + 1:]
p.write_text(s, encoding="utf-8")
print("prctl hook inserted into kernel/sys.c")
