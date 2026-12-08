#!/usr/bin/env python3
"""Audio for the demo video: voice-over segments placed on the timeline from edl.py, the original pad under them
(ducked while the voice speaks), then two-pass EBU R128 loudness normalisation (-16 LUFS, true peak -1.5 dBTP).
  mix.py <edl.py> <out.wav>"""
import importlib.util, json, os, re, subprocess, sys
import numpy as np
import soundfile as sf

SR = 48000
edl_path, out = sys.argv[1], sys.argv[2]
sys.path.insert(0, os.path.dirname(os.path.abspath(edl_path)))
spec = importlib.util.spec_from_file_location("edl", edl_path); edl = importlib.util.module_from_spec(spec); spec.loader.exec_module(edl)
VB = edl.VB
tmp = os.path.join(VB, "audio"); os.makedirs(tmp, exist_ok=True)


def read48(p):
    q = os.path.join(tmp, os.path.basename(p) + ".48k.wav")
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", p, "-ar", str(SR), "-ac", "1", q], check=True)
    return sf.read(q, dtype="float64")[0]


def lufs(x):
    p = os.path.join(tmp, "_m.wav"); sf.write(p, x, SR)
    r = subprocess.run(["ffmpeg", "-hide_banner", "-i", p, "-af", "ebur128", "-f", "null", "-"], capture_output=True, text=True).stderr
    return float(re.findall(r"I:\s+(-?[\d.]+) LUFS", r)[-1])


n = int(edl.TOTAL * SR)
vo = np.zeros(n)
for sid, at in edl.VO_AT.items():
    x = read48(os.path.join(VB, "vo", sid + ".wav"))
    i = int(at * SR); vo[i:i + len(x)] += x[: n - i]

pad, sr = sf.read(os.path.join(VB, "audio", "pad.wav"), dtype="float64")
assert sr == SR
pad = pad[:n] if len(pad) >= n else np.pad(pad, ((0, n - len(pad)), (0, 0)))
t = np.arange(n) / SR
pad *= np.minimum(1, np.clip((edl.TOTAL - t) / 4.0, 0, 1))[:, None]          # fade out over the end card

# ducking envelope from the voice: 40 ms RMS, then attack 0.25 s / release 0.9 s
blk = int(0.04 * SR)
rms = np.sqrt(np.convolve(vo ** 2, np.ones(blk) / blk, mode="same"))
active = (rms > 10 ** (-40 / 20)).astype(float)
duck = np.zeros(n); g = 0.0
a_up, a_dn = 1 - np.exp(-1 / (0.25 * SR)), 1 - np.exp(-1 / (0.9 * SR))
for k in range(0, n, 480):                       # 10 ms steps
    target = active[k:k + 480].max()
    for _ in range(1):
        g += (target - g) * (1 - (1 - (a_up if target > g else a_dn)) ** 480)
    duck[k:k + 480] = g

L_vo = lufs(vo)
L_pad = lufs(pad.mean(1))
# pad sits 24 dB under the voice while she speaks, 15 dB under in the pauses and on the cards
base = 10 ** ((L_vo - 15 - L_pad) / 20)
gain = base * 10 ** ((-9 * duck) / 20)
mix = np.stack([vo, vo], 1) + pad * gain[:, None]
raw = os.path.join(tmp, "mix_raw.wav"); sf.write(raw, mix.astype(np.float32), SR)
print(f"voice {L_vo:.1f} LUFS, pad {L_pad:.1f} LUFS, pad gain {20*np.log10(base):.1f} dB (ducked a further 9 dB)")

# two-pass loudnorm
r = subprocess.run(["ffmpeg", "-hide_banner", "-i", raw, "-af", "loudnorm=I=-16:TP=-1.5:LRA=11:print_format=json", "-f", "null", "-"],
                   capture_output=True, text=True).stderr
m = json.loads(r[r.rindex("{"):r.rindex("}") + 1])
flt = (f"loudnorm=I=-16:TP=-1.5:LRA=11:measured_I={m['input_i']}:measured_TP={m['input_tp']}:measured_LRA={m['input_lra']}:"
       f"measured_thresh={m['input_thresh']}:offset={m['target_offset']}:linear=true")
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", raw, "-af", flt, "-ar", str(SR), out], check=True)
r = subprocess.run(["ffmpeg", "-hide_banner", "-i", out, "-af", "ebur128=peak=true", "-f", "null", "-"], capture_output=True, text=True).stderr
print(out, re.findall(r"I:\s+(-?[\d.]+) LUFS", r)[-1], "LUFS; true peak", re.findall(r"Peak:\s+(-?[\d.]+) dBFS", r)[-1], "dBTP")
