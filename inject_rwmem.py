#!/usr/bin/env python3
from pathlib import Path

k = Path("drivers/misc/Kconfig")
s = k.read_text(encoding="utf-8")
if "config RWMEM_BUILTIN" not in s:
    block = """
config RWMEM_BUILTIN
	bool "Built-in memory R/W driver"
	depends on ARM64
	help
	  Built-in rwmem driver.
"""
    idx = s.rfind("endmenu")
    if idx < 0:
        raise SystemExit("endmenu not found")
    s = s[:idx] + block + s[idx:]
    k.write_text(s, encoding="utf-8")
    print("Kconfig inserted")

m = Path("drivers/misc/Makefile")
t = m.read_text(encoding="utf-8")
if "RWMEM_BUILTIN" not in t:
    t += "obj-$(CONFIG_RWMEM_BUILTIN)\t+= rwmem_builtin.o\n"
    m.write_text(t, encoding="utf-8")
    print("Makefile inserted")
print("inject done")
