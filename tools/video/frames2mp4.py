#!/usr/bin/env python3
"""Turn a capture.mjs frame folder (variable-rate screencast frames with real timestamps) into a constant 30 fps
lossless-ish intermediate clip.  frames2mp4.py <framedir> <out.mp4> [start_s] [end_s]"""
import json, os, subprocess, sys
d, out = sys.argv[1], sys.argv[2]
fr = json.load(open(os.path.join(d, "frames.json")))
start = float(sys.argv[3]) if len(sys.argv) > 3 else fr[0]["t"]
end = float(sys.argv[4]) if len(sys.argv) > 4 else fr[-1]["t"] + 0.5
lst = os.path.join(d, "concat.txt")
# frames shown during [start, end): the last frame at or before start, then every later one
sel = [x for x in fr if x["t"] <= start][-1:] + [x for x in fr if start < x["t"] < end]
with open(lst, "w") as f:
    f.write("ffconcat version 1.0\n")
    for i, x in enumerate(sel):
        t_on = max(x["t"], start)
        t_off = sel[i + 1]["t"] if i + 1 < len(sel) else end
        f.write(f"file '{x['f']}'\nduration {max(t_off - t_on, 0.001):.4f}\n")
    f.write(f"file '{sel[-1]['f']}'\n")
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "concat", "-safe", "0", "-i", lst, "-vf", "fps=30,format=yuv420p",
                "-c:v", "libx264", "-preset", "medium", "-crf", "12", out], check=True)
print(out, f"{end - start:.2f}s from {len(sel)} frames")
