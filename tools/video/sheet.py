#!/usr/bin/env python3
"""Contact sheet of a capture at given times, for reviewing takes.  sheet.py <capdir> <out.jpg> t1 t2 ..."""
import bisect, json, os, sys
from PIL import Image, ImageDraw
d, out, ts = sys.argv[1], sys.argv[2], [float(x) for x in sys.argv[3:]]
fr = json.load(open(os.path.join(d, "frames.json"))); tt = [x["t"] for x in fr]
ims = []
for t in ts:
    i = max(0, bisect.bisect(tt, t) - 1)
    im = Image.open(os.path.join(d, fr[i]["f"])).convert("RGB"); im.thumbnail((640, 640))
    ImageDraw.Draw(im).text((8, 8), f"{t:.1f}s", fill=(255, 0, 0)); ims.append(im)
cols = 3; w = max(i.width for i in ims); h = max(i.height for i in ims)
sh = Image.new("RGB", (w * cols, h * ((len(ims) + cols - 1) // cols)), "white")
for k, im in enumerate(ims): sh.paste(im, ((k % cols) * w, (k // cols) * h))
sh.save(out, quality=85)
