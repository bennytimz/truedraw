#!/usr/bin/env python3
"""Record a growing text file (e.g. the QEMU serial log) with timestamps: JSON lines {"t": seconds, "d": text}.
Used for the demo video's real QNX boot footage.  rec_file.py <file> <out.jsonl> <seconds>"""
import json, os, sys, time
src, out, dur = sys.argv[1], sys.argv[2], float(sys.argv[3])
t0, pos = time.monotonic(), 0
with open(out, "w") as o:
    while time.monotonic() - t0 < dur:
        try:
            with open(src, "rb") as f:
                f.seek(pos); d = f.read()
            if len(d) < 0: pass
            if d:
                pos += len(d); o.write(json.dumps({"t": round(time.monotonic() - t0, 3), "d": d.decode("utf-8", "replace")}) + "\n"); o.flush()
        except FileNotFoundError:
            pos = 0
        time.sleep(0.03)
