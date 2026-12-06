#!/usr/bin/env python3
from pathlib import Path

p = Path("kernel/sys.c")
s = p.read_text(encoding="utf-8")

if "rwmem_prctl_dispatch" in s:
    print("prctl hook already present")
    raise SystemExit(0)

# Insert only in the main switch's default branch: ordinary prctl commands
# stay zero-overhead, only unknown options (our custom commands) hit the hook.
old = "default:\n\t\terror = -EINVAL;\n\t\tbreak;"
new = """default:
#ifdef CONFIG_RWMEM_BUILTIN
	{
		extern long rwmem_prctl_dispatch(int option, unsigned long arg2);
		long __rwmem_ret = rwmem_prctl_dispatch(option, arg2);
		if (__rwmem_ret != -ENOSYS)
			return __rwmem_ret;
	}
#endif
	error = -EINVAL;
	break;"""

if old not in s:
    raise SystemExit("prctl default branch anchor not found")

s = s.replace(old, new, 1)
p.write_text(s, encoding="utf-8")
print("prctl hook inserted at default branch")
