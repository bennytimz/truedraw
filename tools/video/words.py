#!/usr/bin/env python3
"""Word timestamps of each voice-over segment with faster-whisper (small.en, local), used to time the burned-in captions
and to check pronunciation (the transcript is printed).  words.py <vo dir>  -> <vo dir>/s<N>.words.json"""
import glob, json, os, subprocess, sys
import soundfile as sf
from faster_whisper import WhisperModel

d = sys.argv[1]
m = WhisperModel("small.en", device="cpu", compute_type="int8")
for p in sorted(glob.glob(os.path.join(d, "s[0-9].wav"))):
    q = p[:-4] + ".16k.wav"
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", p, "-ar", "16000", "-ac", "1", q], check=True)
    a, _ = sf.read(q, dtype="float32")
    segs, _ = m.transcribe(a, word_timestamps=True, beam_size=5)
    ws = [(w.word, round(w.start, 2), round(w.end, 2)) for s in segs for w in s.words]
    json.dump(ws, open(p[:-4] + ".words.json", "w"))
    print(os.path.basename(p), "".join(w[0] for w in ws))
