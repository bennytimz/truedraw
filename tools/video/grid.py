#!/usr/bin/env python3
"""Source frame with a labelled 100 px grid (full-resolution coordinates), downscaled, for choosing crops.
  grid.py <capdir> <t> <out.jpg> [scale]"""
import bisect, json, os, sys
from PIL import Image, ImageDraw
d, t, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
sc = float(sys.argv[4]) if len(sys.argv) > 4 else 0.5
fr = json.load(open(os.path.join(d, "frames.json"))); ts = [x["t"] for x in fr]
im = Image.open(os.path.join(d, fr[max(0, bisect.bisect_right(ts, t) - 1)]["f"])).convert("RGB")
dr = ImageDraw.Draw(im)
for x in range(0, im.width, 100):
    dr.line((x, 0, x, im.height), fill=(255, 0, 255) if x % 500 == 0 else (255, 150, 255), width=2 if x % 500 == 0 else 1)
    dr.text((x + 3, 3), str(x), fill=(200, 0, 200))
for y in range(0, im.height, 100):
    dr.line((0, y, im.width, y), fill=(0, 160, 255) if y % 500 == 0 else (140, 200, 255), width=2 if y % 500 == 0 else 1)
    dr.text((3, y + 3), str(y), fill=(0, 100, 220))
im.resize((int(im.width * sc), int(im.height * sc)), Image.LANCZOS).save(out, quality=85)
