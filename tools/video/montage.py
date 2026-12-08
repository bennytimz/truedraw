#!/usr/bin/env python3
"""Tile review stills (2 columns, half size) into one image.  montage.py out.jpg in1.jpg in2.jpg ..."""
import sys
from PIL import Image, ImageDraw
out, ins = sys.argv[1], sys.argv[2:]
ims = [Image.open(p).convert("RGB").resize((960, 540)) for p in ins]
sh = Image.new("RGB", (1920 + 10, (540 + 10) * ((len(ims) + 1) // 2)), "white")
for k, (im, p) in enumerate(zip(ims, ins)):
    ImageDraw.Draw(im).text((6, 6), p.rsplit("/", 1)[-1], fill=(255, 0, 0))
    sh.paste(im, ((k % 2) * 970, (k // 2) * 550))
sh.save(out, quality=88)
