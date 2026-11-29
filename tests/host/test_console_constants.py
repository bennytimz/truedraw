#!/usr/bin/env python3
"""Numbers the console draws (tolerance band, syringe capacity) must equal the QNX sources that own them."""
import os, re, sys
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
rd = lambda p: open(os.path.join(R, p)).read()
npass = nfail = 0
def check(ok, name, detail):
    global npass, nfail
    npass += bool(ok); nfail += not ok
    print(f"{'PASS' if ok else 'FAIL'} CON-{name} {detail}")
grav = int(re.search(r"#define TD_GRAV_TOLERANCE_PPM_DEFAULT\s+(\d+)", rd("core/td_grav.h"))[1])
con = int(re.search(r"TOLERANCE_PPM = (\d+)", rd("console/src/domain.tsx"))[1])
check(grav == con, "01", f"tolerance core {grav} ppm, console {con} ppm")
dil = int(re.search(r"#define DILUENT_VIAL_UL\s+(\d+)", rd("qnx/plant/plant.c"))[1])
cell = rd("console/src/Cell.tsx")
check(f"/ {dil}" in cell, "02", f"diluent vial capacity plant {dil} uL used for the 2D fill level")
print(f"RESULT test_console_constants pass={npass} fail={nfail}")
sys.exit(1 if nfail else 0)
