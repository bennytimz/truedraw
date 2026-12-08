"""Edit decision list for the TrueDraw demo video (read by compose.py and mix.py).
Times are seconds on the output timeline. Crop rectangles are (x, y, width) in source pixels (height = width * 9/16).
Source times (t0) come from the capture logs and marks in build/video/cap/<take>/."""
import json, os, re
from PIL import Image, ImageDraw
import compose as C

VB = C.VB
FULL = 1920

# voice-over segment start times on the output timeline (durations come from build/video/vo/durations.json)
VO_AT = {"s1": 2.6, "s2": 9.2, "s3": 32.0, "s4": 50.7, "s5": 70.2, "s6": 93.6, "s7": 118.1, "s8": 139.3, "s9": 155.5}
END_CARD_AT, END_CARD_DUR = 170.2, 7.1
TOTAL = END_CARD_AT + END_CARD_DUR
DISCLAIMER = ("TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, "
              "has not been clinically validated, and must not be used to prepare medication for patients.")
# where the correct (diluent-slot, NaCl 0.9 %) vial sits in the static vial-rack take t11 (source pixels)
CHECK = {"x": 962, "y": 290, "r": 50}


# ---------------------------------------------------------------- terminal sessions
def boot_events(start=0.5):
    """Real serial-console output of the demo image's boot (rec_file.py), from the security-policy step on.
    Firmware/emulated-device lines (third-party product names, no TrueDraw content) are left out."""
    rows, t_first = [], None
    buf, last_t = "", 0
    for x in C.jsonl("boot.jsonl"):
        buf += C.clean(x["d"]); last_t = x["t"]
        while "\n" in buf:
            line, buf = buf.split("\n", 1)
            rows.append((last_t, line.strip()))
    keep = []
    for t, l in rows:
        if t_first is None and "Loading security policy" not in l: continue
        if t_first is None: t_first = t
        if not l or re.search(r"Path=|target=|QEMU|overriding mask|ACPI|UEFI|Booting from|iPXE|SeaBIOS|Press Ctrl", l): continue
        for part in re.split(r"#\s*(?=--->)", l):          # two lines interleaved on the serial port
            part = part.strip()
            if part and (not keep or keep[-1][1] != part):
                keep.append((t, part))
    return [("out", start + (t - t_first), l + "\n") for t, l in keep]


def cmd_events(name, at=0.6, cps=16, gap=0.35):
    L = C.jsonl(name)
    hdr = L[0]
    ev = [("type", at, hdr["prompt"] + " ", hdr["cmd"], cps)]
    t_enter = at + len(hdr["cmd"]) / cps + gap
    for x in L[1:]:
        ev.append(("out", t_enter + x["t"], C.clean(x["d"])))
    return ev


def judge_events():
    """The real clean-clone `make judge` run, time-lapsed: about 10 minutes of output in about 4 s, then the scorecard."""
    L = C.jsonl("judge.jsonl")
    hdr = L[0]
    ev = [("type", 0.4, hdr["prompt"] + " ", hdr["cmd"], 14)]
    text = "".join(C.clean(x.get("d", "")) for x in L[1:])
    lines = text.split("\n")
    out = [l for l in lines if not re.search(r"^== (KVM|host:|optional F3-LLM)|^Artifacts:|^make: ", l)]
    i_sc = next(i for i, l in enumerate(out) if l.startswith("TrueDraw judge scorecard"))
    pre, post = out[:i_sc], out[i_sc:]
    for k, l in enumerate(pre):
        ev.append(("out", 1.3 + 3.6 * k / max(1, len(pre) - 1), l + "\n"))
    ev.append(("out", 5.3, "\n".join(post).rstrip() + "\n\n\n\n\n"))
    return ev


# ---------------------------------------------------------------- README evidence table (rendered from README.md)
def readme_image():
    md = open(os.path.join(C.ROOT, "README.md")).read().split("\n")
    i0 = next(i for i, l in enumerate(md) if l.startswith("## Evidence: claim"))
    rows = []
    for l in md[i0:]:
        if l.startswith("## ") and rows: break
        m = re.match(r"\| (F\d) \| (.*?) \| (.*?) \| (.*?) \|", l)
        if m and not re.search(r"Gemini|QEMU|WSL|Google", l):
            claim = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", m.group(2)).replace("**", "").replace("`", "").replace("*", "").replace("→", "->")
            ids = m.group(4).replace("`", "")
            rows.append((m.group(1), claim, ids))
    S = 1.5
    Wd = int(1920 * S)
    f = C.font("sans", int(26 * S)); fb = C.font("bold", int(26 * S)); fh = C.font("bold", int(40 * S)); fs = C.font("sans", int(22 * S))
    colx = [int(110 * S), int(230 * S), int(1450 * S)]
    claim_w = int(1180 * S)
    lh = int(38 * S)
    blocks = [(r, C.wrap(r[1], f, claim_w)) for r in rows]
    Ht = int(260 * S) + sum(max(1, len(b)) * lh + int(34 * S) for _, b in blocks) + int(140 * S)
    im = Image.new("RGB", (Wd, Ht), (236, 240, 241))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((int(60 * S), int(50 * S), Wd - int(60 * S), Ht - int(40 * S)), radius=int(14 * S), fill=(255, 255, 255), outline=(214, 220, 224), width=2)
    d.text((colx[0], int(90 * S)), "README.md · Evidence: claim, proof, test", font=fh, fill=(24, 28, 36))
    d.text((colx[0], int(150 * S)), "Each claim names the file with the proof and the test IDs that make judge runs.", font=fs, fill=(96, 104, 112))
    y = int(220 * S)
    for k, txt in enumerate(["#", "Claim", "Test IDs"]):
        d.text((colx[k], y), txt, font=fs, fill=(96, 104, 112))
    y += int(44 * S)
    d.line((colx[0], y - int(8 * S), Wd - int(110 * S), y - int(8 * S)), fill=(24, 28, 36), width=3)
    for (fid, _, ids), lines in blocks:
        d.text((colx[0], y), fid, font=fb, fill=(64, 52, 196))
        for j, ln in enumerate(lines):
            d.text((colx[1], y + j * lh), ln, font=f, fill=(24, 28, 36))
        for j, ln in enumerate(C.wrap(ids, fs, int(330 * S))):
            d.text((colx[2], y + j * lh + int(3 * S)), ln, font=fs, fill=(70, 78, 86))
        y += max(1, len(lines)) * lh + int(34 * S)
        d.line((colx[0], y - int(18 * S), Wd - int(110 * S), y - int(18 * S)), fill=(222, 226, 230), width=2)
    return im


# ---------------------------------------------------------------- captions from the voice-over
NUM = {"twenty-four": "24", "one hundred and forty-eight": "148"}


def captions():
    script = json.load(open(os.path.join(C.HERE, "vo_script.json")))
    dur = json.load(open(os.path.join(VB, "vo", "durations.json")))
    out = []
    for s in script:
        at = VO_AT[s["id"]]
        words = json.load(open(os.path.join(VB, "vo", s["id"] + ".words.json")))
        # cumulative letter positions in the recogniser's words (numbers spelled out to match the script)
        wl, acc = [], 0
        for w, a, b in words:
            ww = w.strip().lower().replace("24", "twentyfour").replace("148", "onehundredandfortyeight")
            n = len(re.sub(r"[^a-z0-9]", "", ww)); wl.append((acc, acc + n, a, b)); acc += n
        text = s["text"]
        letters = lambda x: len(re.sub(r"[^a-z0-9]", "", x.lower()))
        total = letters(text)
        # chunks: sentences (and clauses after ';' or ':'), merged while short
        parts = []
        for sent in re.split(r"(?<=[.?!])\s+", text):
            parts += re.split(r"(?<=[;:])\s+", sent) if len(sent) > 95 else [sent]
        chunks = []
        for p in parts:
            if chunks and len(chunks[-1]) + len(p) < 58: chunks[-1] += " " + p
            else: chunks.append(p)
        pos = 0
        times = []
        for c in chunks:
            frac = pos / total * acc
            t = next((a for x0, x1, a, b in wl if x1 > frac), wl[-1][2])
            times.append(t); pos += letters(c)
        for k, c in enumerate(chunks):
            a = at + times[k] - 0.05
            b = at + (times[k + 1] - 0.08 if k + 1 < len(chunks) else dur[s["id"]] + 0.35)
            disp = c
            for x, y in NUM.items(): disp = disp.replace(x, y)
            if disp.strip() == "Every dose, measured." and s["id"] == "s9": continue   # shown as the tagline instead
            out.append({"a": a, "b": b, "text": disp})
    return out


# ---------------------------------------------------------------- tagline overlay
def tagline(at):
    def ov(img, lt):
        a = C.ease((lt - at) / 1.2)
        if a <= 0: return
        f = C.font("bold", 76)
        txt = "Every dose, measured."
        o = Image.new("RGBA", img.size, (0, 0, 0, 0)); d = ImageDraw.Draw(o)
        w = f.getlength(txt)
        y = 860 - 18 * a
        d.rounded_rectangle((960 - w / 2 - 44, y - 62, 960 + w / 2 + 44, y + 62), radius=20, fill=(10, 12, 16, int(170 * a)))
        d.text((960, y), txt, font=f, fill=(255, 255, 255, int(255 * a)), anchor="mm")
        img.paste(o, (0, 0), o)
    return ov


# ---------------------------------------------------------------- shots
def build():
    T = C.Term
    boot = T(boot_events(), "QNX 8.0 target · serial console", cols=96, rows=22)
    proof = T(cmd_events("qnxproof.jsonl"), "host · make qnx-proof (ssh to the QNX target)", cols=96, rows=22,
              highlight=[r"QNX truedraw 8\.0\.0.*", r"system/truedraw/bin/\w+"])
    f4 = T(cmd_events("f4.jsonl", cps=22), "QNX target · shell as the AI gateway (type gateway_t, uid 0)", cols=116, rows=22,
           highlight=[r"open\(/dev/arm,O_RDWR\)"])
    judge = T(judge_events(), "host · make judge (fresh clean clone)", cols=148, rows=30, highlight=[r"OVERALL: PASS.*"])
    rd = readme_image()

    sh = []
    def add(at, dur, **k):
        k.update(at=at, dur=dur); k.setdefault("xf", 0.45); sh.append(k)

    add(0.0, 3.0, kind="card", xf=0.01, lines=[([("TrueDraw", "bold", 92, (255, 255, 255)), ("  ·  Every dose, measured.", "sans", 60, (205, 212, 222))], 0, 150)])
    add(2.4, 7.2, kind="cap", cap="t01_vials", t0=2.0, r0=(0, 0, 1920), r1=(170, 110, 1580), xf=0.9,
        tags=[{"text": "Simulated cell · driven by live QNX telemetry", "from": 1.0}])
    add(9.2, 22.9, kind="cap", cap="t02_overview", t0=1.0, r0=(0, 0, 1920), r1=(230, 110, 1460),
        tags=[{"text": "A story told to me by my preceptor", "from": 0.9, "to": 21.8}])
    add(31.6, 6.3, kind="term", term=boot, r0=(0, 0, 1920), r1=(90, 50, 1700),
        tags=[{"text": "Real footage: the demo image booting QNX 8.0 in a virtual machine", "size": 26, "xy": "tr"}])
    add(37.5, 13.0, kind="term", term=proof, r0=(0, 0, 1920), r1=(60, 90, 1380))
    # normal order
    add(50.1, 4.6, kind="cap", cap="t03a", t0=0.6, r0=(930, 360, 990), r1=(940, 560, 980),
        tags=[{"text": "Signed order (synthetic patient), then the deterministic rules"}])
    add(54.3, 6.0, kind="cap", cap="t03b", t0=14.0, r0=(0, 0, 1920), r1=(0, 0, 1660),
        tags=[{"text": "Interlock armed: permit to move"}])
    add(59.9, 4.0, kind="phone", cap="t04", t0=9.0, z0=1.0, z1=1.07, dy=-30,
        tags=[{"text": "The same console on a phone"}])
    add(63.5, 3.4, kind="cap", cap="t03a", t0=18.6, r0=(0, 630, 1150), r1=(30, 700, 1000),
        tags=[{"text": "Balance: simulated scale, read by QNX"}])
    add(66.5, 4.3, kind="cap", cap="t03a", t0=23.8, r0=(540, 170, 1380), r1=(540, 900, 1380))
    # F1 / F1b
    add(70.4, 10.8, kind="cap", cap="t05a", t0=0.8, r0=(395, 330, 1525), r1=(790, 420, 1130),
        tags=[{"text": "F1 · infant (4 months, 6 kg): ceftriaxone IV with lidocaine as the diluent", "size": 28}])
    add(80.8, 6.6, kind="cap", cap="t05b", t0=2.0, r0=(0, 0, 1920), r1=(170, 0, 1500),
        tags=[{"text": "F1b · lidocaine vial in the diluent slot: the interlock never arms", "size": 28}])
    add(87.0, 6.0, kind="cap", cap="t05a", t0=14.3, r0=(790, 820, 1130), r1=(840, 900, 1080))
    # AI containment
    add(92.6, 6.6, kind="cap", cap="t06", t0=0.5, speed=0.0, r0=(0, 120, 1100), r1=(30, 150, 960),
        tags=[{"text": "Synthetic prescription with an injected instruction"}])
    add(98.8, 2.6, kind="cap", cap="t06", t0=0.9, r0=(0, 200, 1300), r1=(0, 220, 1240))
    add(101.0, 7.0, kind="cap", cap="t06", t0=54.0, r0=(900, 100, 1020), r1=(900, 520, 1020),
        tags=[{"text": "Model's answer after 52 s · stored as an unsigned draft", "size": 28}])
    add(107.6, 10.5, kind="term", term=f4, r0=(0, 0, 1920), r1=(40, 40, 1790))
    # faults
    add(117.7, 4.4, kind="cap", cap="t07b", t0=17.6, r0=(0, 0, 1920), r1=(0, 0, 1700),
        tags=[{"text": "F6 · controller killed mid-draw (SIGKILL)"}])
    add(121.7, 3.6, kind="cap", cap="t07a", t0=11.9, r0=(0, 0, 1500), r1=(0, 0, 1380))
    add(124.9, 4.4, kind="cap", cap="t07a", t0=13.6, r0=(700, 1250, 1220), r1=(760, 1290, 1120))
    add(128.9, 3.8, kind="cap", cap="t08_f5_3d", t0=8.6, r0=(0, 0, 1920), r1=(0, 0, 1700),
        tags=[{"text": "F5 · stuck plunger"}])
    add(132.3, 3.6, kind="cap", cap="t09_f8_3d", t0=9.0, r0=(0, 0, 1920), r1=(0, 0, 1720),
        tags=[{"text": "F8 · sash opens during motion"}])
    add(135.5, 4.0, kind="cap", cap="t07a", t0=13.8, r0=(0, 1150, 1700), r1=(0, 1380, 1500),
        tags=[{"text": "Fault lab: F1–F9"}])
    # evidence
    add(139.1, 9.6, kind="term", term=judge, r0=(60, 40, 1800), r1=(0, 0, 1920),
        tags=[{"text": "Real run of about 10 minutes, shown sped up", "size": 26, "xy": "tr"}])
    add(148.3, 3.8, kind="cap", cap="t10", t0=1.0, r0=(0, 1140, 1300), r1=(40, 1190, 1220),
        tags=[{"text": "Measured in the virtual machine, 2D view only", "size": 28}])
    add(151.7, 4.1, kind="image", image=rd, r0=(0, 0, 2880), r1=(80, max(0, rd.height - 1500), 2600))
    # close
    add(155.4, 15.2, kind="cap", cap="t11_vials_static", t0=1.0, r0=(0, 0, 1920), r1=(190, 70, 1540),
        check=dict(CHECK, at=8.6), overlays=[tagline(11.4)])
    add(END_CARD_AT, END_CARD_DUR, kind="card", xf=0.7,
        lines=[([(l, "sans", 44, (230, 234, 240))], 0, 66) for l in C.wrap(DISCLAIMER, C.font("sans", 44), 1300)])
    return sh, captions(), TOTAL
