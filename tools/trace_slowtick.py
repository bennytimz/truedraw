#!/usr/bin/env python3
"""
Who ran while the controller's slowest iterations waited? (QNX kernel trace, traceprinter text output.)

  tools/trace_slowtick.py idle.txt [--top 3] [--name controller] [--tid 1]

For each of the N longest controller iterations (THRUNNING after the timer expiry -> next THNANOSLEEP), prints, per CPU,
how long each thread was RUNNING inside that interval, with its priority as recorded by the trace when available, plus
the time no thread was recorded as running ("idle"). The controller's own time is included. Answers whether a slow tick was
spent in Zone A servers, in other guest threads (network, USB, filesystem, procnto) or idle.
"""
import re, sys, argparse
from collections import defaultdict

EV = re.compile(r"^t:0x([0-9a-f]+) CPU:(\d+) (\S+)\s+:(\S+)\s*(.*)$")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file"); ap.add_argument("--top", type=int, default=3)
    ap.add_argument("--name", default="controller"); ap.add_argument("--tid", type=int, default=1)
    a = ap.parse_args()
    lines = open(a.file).read().split("\n")
    cps = int(re.search(r"TRACE_CYCLES_PER_SEC:: (\d+)", "\n".join(lines[:40]))[1])
    names = {}
    for i, l in enumerate(lines):
        if ":PROCCREATE_NAME" in l:
            p = re.search(r"pid:(\d+)", lines[i + 2]); n = re.search(r"name:(\S+)", lines[i + 3])
            if p and n:
                names[p[1]] = n[1].split("/")[-1]
    pid = next((p for p, n in names.items() if n == a.name), None)
    me = f"pid:{pid} tid:{a.tid}"
    # per-CPU run segments: (start, end, "pid tid")
    segs, running, iters = [], {}, []
    state, run_t = "?", None
    t_end = 0
    for l in lines:
        m = EV.match(l)
        if not m:
            continue
        t, cpu, ev, rest = int(m[1], 16) / cps, m[2], m[4], m[5]
        t_end = t
        th = re.match(r"pid:(\d+) tid:(\d+)", rest.strip())
        if ev == "THRUNNING" and th:
            if cpu in running:
                segs.append((running[cpu][0], t, cpu, running[cpu][1]))
            running[cpu] = (t, f"{th[1]}:{th[2]}")
        elif ev in ("THREADY", "THNANOSLEEP", "THRECEIVE", "THREPLY", "THSEND", "THSIGWAITINFO", "THCONDVAR", "THMUTEX",
                    "THSEM", "THINTR", "THSTOPPED", "THDEAD", "THWAITTHREAD", "THWAITPAGE", "THNET_REPLY", "THNET_SEND", "THJOIN") and th:
            key = f"{th[1]}:{th[2]}"
            if cpu in running and running[cpu][1] == key:
                segs.append((running[cpu][0], t, cpu, key)); del running[cpu]
        if me + " " in rest + " ":
            if ev == "THNANOSLEEP":
                if run_t is not None:
                    iters.append((t - run_t, run_t, t))
                state, run_t = "sleep", None
            elif ev == "THREADY" and state == "sleep":
                state = "ready"
            elif ev == "THRUNNING" and state == "ready":
                run_t, state = t, "run"
    for d, t0, t1 in sorted(iters, reverse=True)[: a.top]:
        print(f"iteration {d * 1e3:.2f} ms at trace t={t0:.4f} s")
        for cpu in sorted({s[2] for s in segs}):
            acc = defaultdict(float)
            for s0, s1, c, k in segs:
                if c != cpu: continue
                lo, hi = max(s0, t0), min(s1, t1)
                if hi > lo: acc[k] += hi - lo
            busy = sum(acc.values())
            parts = ", ".join(f"{names.get(k.split(':')[0], k.split(':')[0])}/t{k.split(':')[1]} {v * 1e3:.2f}"
                              for k, v in sorted(acc.items(), key=lambda kv: -kv[1]) if v > 5e-5)
            print(f"  CPU {cpu}: busy {busy * 1e3:.2f} ms, not running a thread {max(0, (t1 - t0) - busy) * 1e3:.2f} ms: {parts}")


if __name__ == "__main__":
    main()
