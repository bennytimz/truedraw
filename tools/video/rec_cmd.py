#!/usr/bin/env python3
"""Run a real command and record its output with timestamps (JSON lines {"t", "d"}), for the demo video's terminal
shots. The first line is {"cmd": <what is shown typed at the prompt>, "prompt": ...}.
  rec_cmd.py <out.jsonl> <prompt> <shown command> -- <argv...>"""
import json, os, pty, subprocess, sys, time
out, prompt, shown = sys.argv[1], sys.argv[2], sys.argv[3]
argv = sys.argv[sys.argv.index("--") + 1:]
m, s = pty.openpty()
p = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=s, stderr=s, close_fds=True)
os.close(s)
t0 = time.monotonic()
with open(out, "w") as o:
    o.write(json.dumps({"cmd": shown, "prompt": prompt}) + "\n")
    while True:
        try:
            d = os.read(m, 4096)
        except OSError:
            break
        if not d:
            break
        o.write(json.dumps({"t": round(time.monotonic() - t0, 3), "d": d.decode("utf-8", "replace")}) + "\n"); o.flush()
p.wait()
print("exit", p.returncode)
