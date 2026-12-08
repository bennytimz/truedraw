#!/usr/bin/env python3
"""Original ambient pad for the demo video, synthesised from scratch (no samples, no downloaded music).
  music.py <out.wav> <seconds>
Slow chord cycle (D major colour), each note three detuned sine partials with a soft octave, long attack/release,
a little filtered air noise, and an FFT convolution reverb. 48 kHz stereo, peak around -12 dBFS before mixing."""
import sys
import numpy as np
import soundfile as sf

SR = 48000
out, dur = sys.argv[1], float(sys.argv[2])
n = int(SR * dur)
t = np.arange(n) / SR
rng = np.random.default_rng(7)


def hz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


# D major colour: Dmaj9, Bm11, Gmaj9, A6sus; low voicings so the pad sits under a voice
CHORDS = [[50, 57, 61, 64, 66], [47, 54, 57, 62, 64], [43, 50, 54, 59, 62], [45, 52, 54, 57, 62]]
STEP, XF = 10.0, 4.0          # seconds per chord, crossfade
L = np.zeros(n); R = np.zeros(n)
k = 0
start = -XF / 2
while start < dur:
    notes = CHORDS[k % len(CHORDS)]
    a, b = max(0.0, start), min(dur, start + STEP + XF)
    i0, i1 = int(a * SR), int(b * SR)
    tt = t[i0:i1] - start
    span = STEP + XF
    env = np.clip(np.minimum(tt / XF, (span - tt) / XF), 0, 1)
    env = np.sin(env * np.pi / 2) ** 2                       # equal-power-ish fades
    for j, m in enumerate(notes):
        f = hz(m)
        amp = 0.16 / (1 + 0.35 * j)
        for side, buf in ((-1, L), (1, R)):
            s = np.zeros_like(tt)
            for c, w in ((-5, 0.33), (0, 0.34), (5, 0.33)):        # detune in cents
                ff = f * 2 ** ((c + side * 1.5) / 1200)
                ph = rng.uniform(0, 2 * np.pi)
                s += w * (np.sin(2 * np.pi * ff * tt + ph) + 0.12 * np.sin(4 * np.pi * ff * tt + ph))
            lfo = 1 + 0.12 * np.sin(2 * np.pi * (0.05 + 0.013 * j) * tt + j + side)
            buf[i0:i1] += amp * env * lfo * s
    start += STEP
    k += 1

# soft air: low-passed noise, very quiet
def lowpass(x, fc):
    X = np.fft.rfft(x); f = np.fft.rfftfreq(len(x), 1 / SR)
    return np.fft.irfft(X / np.sqrt(1 + (f / fc) ** 4), len(x))

air = lowpass(rng.standard_normal(n), 900)
air /= np.abs(air).max() + 1e-9
L += 0.02 * air; R += 0.02 * np.roll(air, 4800)
L, R = lowpass(L, 2400), lowpass(R, 2400)

# reverb: exponentially decaying noise impulse (2.8 s), FFT convolution
ir_n = int(2.8 * SR)
irt = np.arange(ir_n) / SR
def ir():
    x = rng.standard_normal(ir_n) * np.exp(-irt / 0.75)
    return lowpass(x, 3000) / np.sqrt(ir_n)
def conv(x, h):
    m = len(x) + len(h) - 1
    N = 1 << (m - 1).bit_length()
    return np.fft.irfft(np.fft.rfft(x, N) * np.fft.rfft(h, N), N)[:len(x)]
L = 0.7 * L + 0.9 * conv(L, ir()); R = 0.7 * R + 0.9 * conv(R, ir())

# overall fade in/out
fade = np.minimum(np.clip(t / 3.0, 0, 1), np.clip((dur - t) / 5.0, 0, 1))
L *= fade; R *= fade
pk = max(np.abs(L).max(), np.abs(R).max())
g = 10 ** (-12 / 20) / pk
sf.write(out, np.stack([L * g, R * g], 1).astype(np.float32), SR)
print(out, f"{dur:.1f}s")
