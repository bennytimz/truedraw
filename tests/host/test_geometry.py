#!/usr/bin/env python3
"""The 3D twin's copy of the arm constants (console/src/twin/geometry.ts) must equal the plant's (qnx/plant/plant.c), and the
station joint angles must reproduce the documented tool positions by forward kinematics. Pure Python, no dependencies."""
import math, os, re, sys
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
plant = open(os.path.join(R, "qnx/plant/plant.c")).read()
ts = open(os.path.join(R, "console/src/twin/geometry.ts")).read()
npass = nfail = 0
def check(ok, name, detail=""):
    global npass, nfail
    npass += bool(ok); nfail += not ok
    print(f"{'PASS' if ok else 'FAIL'} GEO-{name} {detail}")
l1 = int(re.search(r"#define ARM_L1_MM (\d+)", plant)[1]); l2 = int(re.search(r"#define ARM_L2_MM (\d+)", plant)[1])
tl1 = float(re.search(r"ARM_L1 = ([\d.]+)", ts)[1]); tl2 = float(re.search(r"ARM_L2 = ([\d.]+)", ts)[1])
check(abs(tl1 * 100 - l1) < 1e-9 and abs(tl2 * 100 - l2) < 1e-9, "01", f"link lengths plant {l1}/{l2} mm, twin {tl1}/{tl2} units")
pq = [tuple(map(int, m)) for m in re.findall(r"\{\s*(\d+),\s*(\d+)\s*\},\s*/\*", plant)]
tq = [tuple(map(int, m)) for m in re.findall(r"\[(\d+),\s*(\d+)\]", re.search(r"STATION_Q[^=]*=\s*(\[.*?\]);", ts, re.S)[1])]
check(len(pq) == 4 and pq == tq, "02", f"station joint angles plant {pq} twin {tq}")
doc = {"HOME": (0, 320), "DILUENT": (-230, 250), "DRUG": (-110, 330), "SCALE": (230, 270)}
for (n, (x, y)), (q1, q2) in zip(doc.items(), pq):
    a, b = math.radians(q1 / 1000), math.radians((q1 + q2) / 1000)
    fx, fy = l1 * math.cos(a) + l2 * math.cos(b), l1 * math.sin(a) + l2 * math.sin(b)
    check(abs(fx - x) < 0.05 and abs(fy - y) < 0.05, f"03-{n}", f"FK ({fx:.2f}, {fy:.2f}) mm vs documented ({x}, {y})")
print(f"RESULT test_geometry pass={npass} fail={nfail}")
sys.exit(1 if nfail else 0)
