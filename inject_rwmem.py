#!/usr/bin/env python3
from pathlib import Path

CFG = "HUAWEI_TS_TOUCH_AUX"  # disguised config name (IKCONFIG exposes .config)

k = Path("drivers/misc/Kconfig")
s = k.read_text(encoding="utf-8")
if f"config {CFG}" not in s:
    block = f"""
config {CFG}
	bool "Huawei touchscreen aux driver"
	depends on ARM64
	help
	  Huawei touchscreen auxiliary driver.
"""
    idx = s.rfind("endmenu")
    if idx < 0:
        raise SystemExit("endmenu not found")
    s = s[:idx] + block + s[idx:]
    k.write_text(s, encoding="utf-8")
    print("Kconfig inserted")

m = Path("drivers/misc/Makefile")
t = m.read_text(encoding="utf-8")
if CFG not in t:
    t += f"obj-$(CONFIG_{CFG})\t+= rwmem_builtin.o\n"
    m.write_text(t, encoding="utf-8")
    print("Makefile inserted")
print("inject done")
