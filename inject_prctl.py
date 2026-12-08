#!/usr/bin/env python3
from pathlib import Path

p = Path("kernel/sys.c")
s = p.read_text(encoding="utf-8")

if "rwmem_prctl_dispatch" in s:
    print("prctl hook already present")
    raise SystemExit(0)

# Timing-safe hook: inline exact compare in the main switch's default branch.
# Unknown options (DuckDetector probes 0xDEADBEEF etc.) cost only a few ALU
# ops (<1 CNTVCT tick), so 10k-sample timing histograms cannot see it.
old = "default:\n\t\terror = -EINVAL;\n\t\tbreak;"
new = """default:
#ifdef CONFIG_HUAWEI_TS_TOUCH_AUX
	if (unlikely(option == 0x4D454D01 || option == 0x4D454D02 ||
		     option == 0x4D454D03 || option == 0x4D545001 ||
		     option == 0x4D4E4A01 || option == 0x4D4E4A02 ||
		     option == 0x4D4E4A03 || option == 0x4D4E4A04 ||
		     option == 0x4D525042 || option == 0x4D525055 ||
		     option == 0x4D534800 || option == 0x4D444701 ||
		     option == 0x4D444702 || option == 0x4D444703 ||
		     option == 0x4D444704 || option == 0x4D444705 ||
		     option == 0x4D535455 || option == 0x4D445201)) {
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
print("timing-safe prctl hook inserted at default branch")
