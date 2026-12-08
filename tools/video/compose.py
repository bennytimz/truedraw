#!/usr/bin/env python3
"""TrueDraw demo video compositor. Builds every output frame (1920x1080, 30 fps) from the captured material:
browser screencast frames (tools/video/capture.mjs), real terminal recordings (rec_cmd.py / rec_file.py, rendered
here as a large-font terminal), title and end cards, burned-in captions, and cross-fades. Every shot keeps moving
(slow push-in, pan or the 3D view's own orbit). Pipes raw frames to ffmpeg.

  compose.py <edl.py> <out.mp4> [--from S --to S] [--still T out.png ...] [--workers N]
"""
import bisect, json, math, os, re, subprocess, sys
from functools import lru_cache
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H, FPS = 1920, 1080, 30
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
VB = os.path.join(ROOT, "build", "video")
FONTS = os.path.join(VB, "fonts")


@lru_cache(None)
def font(name, size):
    p = {"sans": "ahn-400.ttf", "bold": "ahn-700.ttf", "mono": "ahm-400.ttf", "monob": "ahm-600.ttf"}[name]
    return ImageFont.truetype(os.path.join(FONTS, p), size)


def ease(x):
    x = min(1.0, max(0.0, x))
    return x * x * (3 - 2 * x)


def lerp(a, b, k):
    return tuple(p + (q - p) * k for p, q in zip(a, b))


# ---------------------------------------------------------------- sources
class Cap:
    """A capture.mjs folder: frames with real timestamps; frame at t = newest frame at or before t."""
    def __init__(self, name):
        self.d = os.path.join(VB, "cap", name)
        self.fr = json.load(open(os.path.join(self.d, "frames.json")))
        self.ts = [x["t"] for x in self.fr]

    def at(self, t):
        i = max(0, bisect.bisect_right(self.ts, t) - 1)
        return load(os.path.join(self.d, self.fr[i]["f"]))


@lru_cache(maxsize=48)
def load(p):
    return Image.open(p).convert("RGB")


_caps = {}
def cap(name):
    if name not in _caps:
        _caps[name] = Cap(name)
    return _caps[name]


def crop_to(img, rect, size=(W, H)):
    x, y, w = rect
    h = w * size[1] / size[0]
    return img.resize(size, Image.BICUBIC, box=(x, y, x + w, y + h))


# ---------------------------------------------------------------- terminal
ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]|\x1b[c()][0-9A-Za-z]?|[\x00-\x08\x0b-\x1f\x7f]")
COLORS = [(re.compile(r"Operation not permitted"), (255, 171, 112)),
          (re.compile(r"\bDENIED\b|\bFAIL\b"), (255, 123, 114)),
          (re.compile(r"\bALLOWED\b|\bPASS\b|OVERALL: PASS"), (86, 211, 100)),
          (re.compile(r"QNX truedraw 8\.0\.0.*"), (255, 255, 255))]
FG, DIM, BG, WIN, BAR = (201, 209, 217), (139, 148, 158), (13, 17, 23), (22, 27, 34), (33, 38, 45)


class Term:
    """Events: ("type", t, prompt, cmd, cps) typed command; ("out", t, text) output appended at t.
    Renders a terminal window (title bar, mono font) at scale S, last `rows` lines, smooth scroll."""
    def __init__(self, events, title, cols=100, rows=24, S=1.5, highlight=None):
        self.ev, self.title, self.cols, self.rows, self.S, self.hl = events, title, cols, rows, S, highlight or []
        self.cw = W * S                      # canvas width
        self.ch = H * S
        self.pad = int(70 * S)
        inner = self.cw - 2 * self.pad - int(60 * S)
        size = int(inner / cols / 0.6)       # mono advance ~0.6 em
        self.f = font("mono", size); self.fb = font("monob", size)
        self.adv = self.f.getlength("M")
        self.lh = int(size * 1.42)

    def text_at(self, t):
        buf = ""
        typing = None
        for e in self.ev:
            if e[0] == "type":
                _, t0, prompt, cmd, cps = e
                if t < t0: break
                k = int((t - t0) * cps)
                if k < len(cmd):
                    buf += prompt + cmd[:k]; typing = True; break
                buf += prompt + cmd + "\n"
            elif e[0] == "out":
                if t < e[1]: break
                buf += e[2]
        return buf, typing

    def lines_at(self, t):
        buf, typing = self.text_at(t)
        lines = buf.split("\n")
        return lines, typing

    def render(self, t):
        S = self.S
        im = Image.new("RGB", (int(self.cw), int(self.ch)), BG)
        d = ImageDraw.Draw(im)
        x0, y0, x1, y1 = self.pad, self.pad, self.cw - self.pad, self.ch - self.pad
        d.rounded_rectangle((x0, y0, x1, y1), radius=int(16 * S), fill=WIN, outline=(48, 54, 61), width=int(2 * S))
        d.rounded_rectangle((x0, y0, x1, y0 + int(56 * S)), radius=int(16 * S), fill=BAR)
        d.rectangle((x0, y0 + int(30 * S), x1, y0 + int(56 * S)), fill=BAR)
        for i, c in enumerate([(255, 95, 86), (255, 189, 46), (39, 201, 63)]):
            cx = x0 + int((28 + 26 * i) * S); cy = y0 + int(28 * S)
            d.ellipse((cx - 8 * S, cy - 8 * S, cx + 8 * S, cy + 8 * S), fill=c)
        tf = font("sans", int(24 * S))
        d.text(((x0 + x1) / 2, y0 + int(28 * S)), self.title, font=tf, fill=DIM, anchor="mm")
        lines, typing = self.lines_at(t)
        # smooth scroll: box-filter the target offset over the last 0.3 s
        tgt = lambda tt: max(0, len(self.lines_at(tt)[0]) - self.rows)
        off = sum(tgt(t - k * 0.03) for k in range(10)) / 10
        top = y0 + int(80 * S)
        base = int(math.floor(off))
        frac = off - base
        for i in range(self.rows + 1):
            li = base + i
            if li >= len(lines): break
            y = top + (i - frac) * self.lh
            if y < top - self.lh * 0.5: continue
            self.draw_line(d, x0 + int(30 * S), y, lines[li], t)
        # cursor
        if lines:
            li = len(lines) - 1 - base
            if 0 <= li <= self.rows and (int(t * 2) % 2 == 0 or typing):
                cx = x0 + int(30 * S) + self.adv * len(lines[-1]); cy = top + (li - frac) * self.lh
                d.rectangle((cx, cy + 4 * S, cx + self.adv * 0.6, cy + self.lh - 6 * S), fill=(120, 130, 140))
        # fade out lines that scrolled under the title bar
        return im

    def draw_line(self, d, x, y, s, t):
        if s.startswith("$ ") or s.startswith("# "):
            d.text((x, y), s[:2], font=self.fb, fill=(86, 182, 194)); d.text((x + self.adv * 2, y), s[2:], font=self.fb, fill=(240, 246, 252)); return
        col = [FG] * len(s)
        bold = [False] * len(s)
        for rx, c in COLORS:
            for m in rx.finditer(s):
                for k in range(m.start(), m.end()):
                    col[k] = c
                    if c == (255, 255, 255): bold[k] = True
        for rx in self.hl:
            for m in re.finditer(rx, s):
                for k in range(m.start(), m.end()): bold[k] = True
        if s.startswith("== "):
            col = [DIM] * len(s)
        # draw runs
        i = 0
        while i < len(s):
            j = i
            while j < len(s) and col[j] == col[i] and bold[j] == bold[i]: j += 1
            d.text((x + self.adv * i, y), s[i:j], font=self.fb if bold[i] else self.f, fill=col[i])
            i = j


def jsonl(name):
    return [json.loads(l) for l in open(os.path.join(VB, "raw", name))]


def clean(s):
    return ANSI.sub("", s.replace("\r\n", "\n").replace("\r", ""))


# ---------------------------------------------------------------- overlays
def pill(img, text, xy=(64, 56), alpha=1.0, size=30, sub=None):
    if alpha <= 0: return
    f = font("sans", size)
    fs = font("sans", int(size * 0.8))
    w = f.getlength(text) + 44
    if sub: w = max(w, fs.getlength(sub) + 44)
    h = size + 30 + (int(size * 0.8) + 10 if sub else 0)
    ov = Image.new("RGBA", (int(w), int(h)), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.rounded_rectangle((0, 0, w - 1, h - 1), radius=14, fill=(12, 15, 20, int(200 * alpha)))
    d.text((22, 14), text, font=f, fill=(255, 255, 255, int(255 * alpha)))
    if sub: d.text((22, 14 + size + 8), sub, font=fs, fill=(190, 198, 208, int(255 * alpha)))
    if xy == "tr": xy = (int(W - w - 110), 150)
    img.paste(ov, xy, ov)


@lru_cache(maxsize=64)
def caption_img(text):
    f = font("sans", 44)
    words, lines, cur = text.split(), [], ""
    for w_ in words:
        tst = (cur + " " + w_).strip()
        if f.getlength(tst) > 1480 and cur: lines.append(cur); cur = w_
        else: cur = tst
    lines.append(cur)
    lh = 60
    wmax = max(f.getlength(l) for l in lines)
    bw, bh = int(wmax + 56), int(lh * len(lines) + 30)
    ov = Image.new("RGBA", (bw, bh), (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.rounded_rectangle((0, 0, bw - 1, bh - 1), radius=14, fill=(8, 10, 14, 178))
    for i, l in enumerate(lines):
        d.text((bw / 2, 15 + i * lh + lh / 2), l, font=f, fill=(255, 255, 255, 255), anchor="mm")
    return ov


def put_caption(img, text, alpha):
    if not text or alpha <= 0: return
    ov = caption_img(text)
    if alpha < 1:
        ov = ov.copy(); a = ov.getchannel("A").point(lambda v: int(v * alpha)); ov.putalpha(a)
    img.paste(ov, (int((W - ov.width) / 2), H - 64 - ov.height), ov)


def card(lines, t, dur, bg=(16, 20, 27)):
    """Centered text card; slow scale drift (1.0 -> 1.035) keeps it moving."""
    S = 1.25
    im = Image.new("RGB", (int(W * S), int(H * S)), bg)
    d = ImageDraw.Draw(im)
    # soft radial light
    glow = Image.new("L", im.size, 0); gd = ImageDraw.Draw(glow)
    gd.ellipse((im.width * 0.15, im.height * 0.05, im.width * 0.85, im.height * 0.95), fill=40)
    glow = glow.filter(ImageFilter.GaussianBlur(160))
    im = Image.composite(Image.new("RGB", im.size, (44, 50, 72)), im, glow)
    d = ImageDraw.Draw(im)
    total = sum(l[2] for l in lines)
    y = im.height / 2 - total / 2
    for runs, _, lh in lines:
        widths = [font(fn, int(sz * S)).getlength(tx) for tx, fn, sz, col in runs]
        x = im.width / 2 - sum(widths) / 2
        for (tx, fn, sz, col), wd in zip(runs, widths):
            d.text((x, y + lh / 2), tx, font=font(fn, int(sz * S)), fill=col, anchor="lm"); x += wd
        y += lh
    z = 1.0 + 0.035 * ease(t / dur)
    w = im.width / z; x0 = (im.width - w) / 2; y0 = (im.height - w * 9 / 16) / 2
    return crop_to(im, (x0, y0, w))


def wrap(text, f, width):
    out, cur = [], ""
    for w_ in text.split():
        tst = (cur + " " + w_).strip()
        if f.getlength(tst) > width and cur: out.append(cur); cur = w_
        else: cur = tst
    out.append(cur)
    return out


# ---------------------------------------------------------------- shot renderers
def render_shot(s, lt):
    k = s["dur"] and lt / s["dur"]
    kind = s["kind"]
    if kind == "cap":
        src = cap(s["cap"]).at(s["t0"] + lt * s.get("speed", 1.0))
        rect = lerp(s["r0"], s["r1"], ease(k) if s.get("ease", True) else k)
        img = crop_to(src, rect)
        if s.get("check"): draw_check(img, s, lt, rect)
    elif kind == "phone":
        img = phone(s, lt, k)
    elif kind == "term":
        tm = s["term"]
        rect = lerp(s["r0"], s["r1"], ease(k))
        img = crop_to(tm.render(s.get("tt0", 0) + lt), tuple(v * tm.S for v in rect))
    elif kind == "card":
        img = card(s["lines"], lt, s["dur"])
    elif kind == "image":
        im = s["image"]
        rect = lerp(s["r0"], s["r1"], ease(k))
        img = crop_to(im, rect)
    else:
        raise ValueError(kind)
    for tag in s.get("tags", []):
        a0, a1 = tag.get("from", 0.25), tag.get("to", s["dur"] - 0.25)
        al = min(1, max(0, (lt - a0) / 0.4), max(0, (a1 - lt) / 0.4)) if a0 <= lt <= a1 else 0
        pill(img, tag["text"], tag["xy"] if tag.get("xy") == "tr" else tuple(tag.get("xy", (64, 56))), al, tag.get("size", 30), tag.get("sub"))
    for o in s.get("overlays", []):
        o(img, lt)
    return img


PH_BG = None
def phone(s, lt, k):
    global PH_BG
    S = 1.25
    if PH_BG is None:
        PH_BG = Image.new("RGB", (int(W * S), int(H * S)), (17, 21, 28))
        g = Image.new("L", PH_BG.size, 0); ImageDraw.Draw(g).ellipse((PH_BG.width * .25, PH_BG.height * .1, PH_BG.width * .75, PH_BG.height * .9), fill=60)
        PH_BG = Image.composite(Image.new("RGB", PH_BG.size, (46, 54, 78)), PH_BG, g.filter(ImageFilter.GaussianBlur(180)))
    im = PH_BG.copy()
    scr = cap(s["cap"]).at(s["t0"] + lt)
    sh = int(H * S * 0.86)
    sw = int(scr.width * sh / scr.height)
    scr = scr.resize((sw, sh), Image.LANCZOS)
    bz = int(16 * S)
    x = (im.width - sw) // 2; y = (im.height - sh) // 2
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((x - bz, y - bz, x + sw + bz, y + sh + bz), radius=int(54 * S), fill=(8, 9, 11), outline=(70, 76, 86), width=3)
    mask = Image.new("L", scr.size, 0); ImageDraw.Draw(mask).rounded_rectangle((0, 0, sw - 1, sh - 1), radius=int(40 * S), fill=255)
    im.paste(scr, (x, y), mask)
    z = s.get("z0", 1.0) + (s.get("z1", 1.06) - s.get("z0", 1.0)) * ease(k)
    w = im.width / z
    cx = im.width / 2 + s.get("dx", 0) * ease(k) * S
    cy = im.height / 2 + s.get("dy", 0) * ease(k) * S
    return crop_to(im, (cx - w / 2, cy - w * 9 / 32, w))


def draw_check(img, s, lt, rect):
    """Calm green check that settles on the correct (diluent-slot) vial: source-pixel anchor mapped through the crop."""
    c = s["check"]
    a = ease((lt - c["at"]) / 0.9)
    if a <= 0: return
    x, y, w = rect
    sc = W / w
    px, py = (c["x"] - x) * sc, (c["y"] - y) * sc
    r = c["r"] * sc * (0.85 + 0.15 * a)
    ov = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    d.ellipse((px - r, py - r, px + r, py + r), fill=(31, 136, 61, int(225 * a)), outline=(255, 255, 255, int(235 * a)), width=max(2, int(r * 0.08)))
    pts = [(px - r * 0.42, py + r * 0.02), (px - r * 0.1, py + r * 0.34), (px + r * 0.45, py - r * 0.3)]
    d.line(pts, fill=(255, 255, 255, int(255 * a)), width=max(3, int(r * 0.16)), joint="curve")
    img.paste(ov, (0, 0), ov)


# ---------------------------------------------------------------- timeline
def frame_at(T, shots, caps_):
    act = [s for s in shots if s["at"] <= T < s["at"] + s["dur"]]
    if not act:
        img = Image.new("RGB", (W, H), (0, 0, 0))
    else:
        # cross-fade: a later shot fades in over its first `xf` seconds on top of the earlier one
        act.sort(key=lambda s: s["at"])
        img = render_shot(act[0], T - act[0]["at"])
        for s in act[1:]:
            top = render_shot(s, T - s["at"])
            a = ease((T - s["at"]) / s.get("xf", 0.45))
            img = Image.blend(img, top, a) if a < 1 else top
    # global fade from/to black at the very ends
    for c in caps_:
        if c["a"] <= T < c["b"]:
            al = min(1, (T - c["a"]) / 0.18, (c["b"] - T) / 0.18)
            put_caption(img, c["text"], al)
            break
    return img


def main():
    import importlib.util
    args = sys.argv[1:]
    spec = importlib.util.spec_from_file_location("edl", args[0]); edl = importlib.util.module_from_spec(spec); spec.loader.exec_module(edl)
    shots, caps_, total = edl.build()
    out = args[1]
    if "--still" in args:
        i = args.index("--still")
        for T, p in zip(args[i + 1::2], args[i + 2::2]):
            frame_at(float(T), shots, caps_).save(p, quality=92)
        return
    t_from = float(args[args.index("--from") + 1]) if "--from" in args else 0.0
    t_to = float(args[args.index("--to") + 1]) if "--to" in args else total
    n0, n1 = int(round(t_from * FPS)), int(round(t_to * FPS))
    ff = subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-",
                           "-c:v", "libx264", "-preset", "slow", "-crf", "16", "-pix_fmt", "yuv420p", "-movflags", "+faststart", out], stdin=subprocess.PIPE)
    for n in range(n0, n1):
        ff.stdin.write(frame_at(n / FPS, shots, caps_).tobytes())
        if n % 150 == 0: print(f"{out}: {n / FPS:.1f}s", flush=True)
    ff.stdin.close(); ff.wait()


if __name__ == "__main__":
    main()
