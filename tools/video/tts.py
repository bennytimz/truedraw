#!/usr/bin/env python3
"""Voice-over for the demo video with Kokoro-82M (Apache-2.0 weights) through kokoro-onnx (MIT), fully local.
  tts.py <vo_script.json> <outdir> [voice] [speed]   -> <outdir>/<id>.wav (24 kHz mono) and durations.json"""
import json, os, sys
import soundfile as sf
from kokoro_onnx import Kokoro
here = os.path.dirname(os.path.abspath(__file__))
models = os.environ.get("KOKORO_DIR", os.path.join(here, "..", "..", "build", "video", "models"))
script, out = json.load(open(sys.argv[1])), sys.argv[2]
voice = sys.argv[3] if len(sys.argv) > 3 else "af_heart"
speed = float(sys.argv[4]) if len(sys.argv) > 4 else 0.92
os.makedirs(out, exist_ok=True)
k = Kokoro(os.path.join(models, "kokoro-v1.0.onnx"), os.path.join(models, "voices-v1.0.bin"))
# pronunciation: say the product as two words and QNX letter by letter
fix = lambda t: t.replace("TrueDraw", "True Draw").replace("QNX", "Q N X").replace("8.0", "eight point oh").replace("IV ", "I V ")
# Yoruba names: espeak reads them as English words ("Eye-uh-mide", "Eye-ba-den"); give the phonemes directly
PHON = {"ˈaɪəmˌaɪd": "ɑːjˈɔːmidˌeɪ", "ˈaɪbædən": "iːbˈɑːdɑːn"}
dur = {}
for s in script:
    ph = k.tokenizer.phonemize(fix(s["text"]), "en-us")
    for a, b in PHON.items(): ph = ph.replace(a, b)
    samples, sr = k.create(ph, voice=voice, speed=speed, lang="en-us", is_phonemes=True)
    sf.write(os.path.join(out, s["id"] + ".wav"), samples, sr)
    dur[s["id"]] = round(len(samples) / sr, 2)
    print(s["id"], dur[s["id"]], "s")
json.dump(dur, open(os.path.join(out, "durations.json"), "w"), indent=1)
