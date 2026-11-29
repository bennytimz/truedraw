#!/usr/bin/env python3
"""
Round-trip test for tools/qr.py: encode, render to PNG, decode with an INDEPENDENT decoder (zxing-cpp), and
compare. Needs: pip install zxing-cpp pillow (any venv). Skips (exit 0, prints SKIP) if the decoder is missing.
  python3 tests/host/test_qr.py
"""
import os, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import qr  # noqa: E402
try:
    import zxingcpp
    from PIL import Image
except ImportError:
    print("SKIP test_qr: zxing-cpp/pillow not installed"); sys.exit(0)

npass = nfail = 0
d = tempfile.mkdtemp()
base = "http://127.0.0.1:8080/audit/TD-1A2B3C4D-000063?h=0x"
cases = ["A", "TD", base + "cf6e25a067ff271d"] + [base + "x" * n for n in (0, 5, 17, 40, 80, 120, 160, 200, 260, 330)]
for i, text in enumerate(cases):
    p = os.path.join(d, f"q{i}.png")
    qr.qr_png(text, p)
    size = len(qr.qr_matrix(text))
    res = zxingcpp.read_barcodes(Image.open(p))
    got = res[0].text if res else None
    ok = got == text
    npass += ok; nfail += not ok
    print(f"{'PASS' if ok else 'FAIL'} QR-{i:02d} len={len(text)} version={(size - 17) // 4} decoded={'same' if ok else repr(got)[:60]}")
print(f"RESULT test_qr pass={npass} fail={nfail}")
sys.exit(1 if nfail else 0)
