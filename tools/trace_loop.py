#!/usr/bin/env python3
"""
Analyse a QNX kernel trace (traceprinter text output) for the TrueDraw controller's control thread.

  traceprinter -f draw.kev > draw.txt
  tools/trace_loop.py draw.txt [--name controller] [--tid 1]

From kernel events only (no application timestamps):
  - timer expiry: the THREADY of the control thread right after its THNANOSLEEP. The period is measured
    between consecutive expiries.
  - scheduling latency: THREADY -> THRUNNING of the control thread (on the same CPU).
  - iteration time: first THRUNNING after the expiry -> next THNANOSLEEP (includes blocking in MsgSend).
  - messages per iteration: SND_MESSAGE events while the control thread is the sender, grouped by receiving process.
"""
import re, sys, argparse, statistics
from collections import Counter, defaultdict

EV = re.compile(r"^t:0x([0-9a-f]+) CPU:(\d+) (\S+)\s+:(\S+)\s*(.*)$")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--name", default="controller")
    ap.add_argument("--tid", type=int, default=1)
    a = ap.parse_args()
    lines = open(a.file).read().split("\n")
    cps = int(re.search(r"TRACE_CYCLES_PER_SEC:: (\d+)", "\n".join(lines[:40]))[1])
    names, pid = {}, None
    for i, l in enumerate(lines):                      # PROCCREATE_NAME blocks: pid line then name line
        if ":PROCCREATE_NAME" in l:
            p = re.search(r"pid:(\d+)", lines[i + 2]); n = re.search(r"name:(\S+)", lines[i + 3])
            if p and n:
                names[p[1]] = n[1].split("/")[-1]
    pid = next((p for p, n in names.items() if n == a.name), None)
    if not pid:
        sys.exit(f"process {a.name} not found in trace")
    me = f"pid:{pid} tid:{a.tid} "
    state, ready_t, run_t = "?", None, None
    expiries, sched_lat, iter_t = [], [], []
    sends, cur_sends = Counter(), Counter()
    running = {}                                       # cpu -> "pid:x tid:y "
    iters = 0
    for l in lines:
        m = EV.match(l)
        if not m:
            continue
        t, cpu, cls, ev, rest = int(m[1], 16) / cps, m[2], m[3], m[4], m[5]
        if ev == "THRUNNING":
            running[cpu] = rest.strip() + " "
        if me in rest:
            if ev == "THNANOSLEEP":
                if run_t is not None:
                    iter_t.append(t - run_t); iters += 1
                    sends.update(cur_sends)
                state, run_t, cur_sends = "sleep", None, Counter()
            elif ev == "THREADY" and state == "sleep":
                expiries.append(t); ready_t, state = t, "ready"
            elif ev == "THRUNNING" and state == "ready":
                sched_lat.append(t - ready_t); run_t, state = t, "run"
        if ev == "SND_MESSAGE" and running.get(cpu) == me and state == "run":
            r = re.search(r"pid:(\d+)", rest)
            if r:
                cur_sends[names.get(r[1], r[1])] += 1
    per = [b - x for x, b in zip(expiries, expiries[1:])]
    us = lambda v: f"{v * 1e6:,.0f} µs"
    print(f"trace: {a.file}  process: {a.name} (pid {pid}) tid {a.tid}  cycles/s: {cps}")
    print(f"timer expiries: {len(expiries)}  complete iterations: {iters}  trace span: {us(expiries[-1] - expiries[0]) if len(expiries) > 1 else '-'}")
    if per:
        print(f"period between expiries: min {us(min(per))}  median {us(statistics.median(per))}  max {us(max(per))}")
    if sched_lat:
        print(f"ready -> running (scheduling latency): min {us(min(sched_lat))}  median {us(statistics.median(sched_lat))}  max {us(max(sched_lat))}")
    if iter_t:
        print(f"iteration (running -> nanosleep, incl. blocking IPC): min {us(min(iter_t))}  median {us(statistics.median(iter_t))}  max {us(max(iter_t))}")
    if iters:
        print("messages sent per iteration (by receiver): " + ", ".join(f"{k} {v / iters:.1f}" for k, v in sends.most_common()))


if __name__ == "__main__":
    main()
