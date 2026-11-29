# Step 5: kernel event tracing, looking at the control loop through the kernel's eyes

**Idea.** The controller measures its own lateness, but that is the application grading itself. QNX's kernel event trace (`tracelogger`, then `traceprinter`) records every thread state change, timer expiry and message, so the 20 ms loop can be checked from outside.

**Security policy note.** Tracing needs the `trace` ability (`TraceEvent()`). Under the enforcing policy even the root shell is refused (`tracelog_start: Operation not permitted`), so there is a dedicated type:
```
allow td_trace_t self:ability { trace prot_exec map_fixed channel_connect:devb_t,slogger_t };
```

**Capture (QNX target, while an order is in DRAW):**
```sh
on -T tdctl_t /system/truedraw/bin/tdctl wait DRAW 20000
on -T td_trace_t tracelogger -s 2 -f /data/var/truedraw/draw.kev      # 2 s, all classes
```
**Decode and analyse (Ubuntu host):**
```bash
scp -P 2222 -i ~/.ssh/truedraw_qnx root@127.0.0.1:/data/var/truedraw/draw.kev .
traceprinter -f draw.kev > draw.txt
python3 tools/trace_loop.py draw.txt          # controller pid found via PROCCREATE_NAME, control thread = tid 1
```
`tools/trace_loop.py` uses kernel events only:
- **timer expiry:** the `THREADY` that follows the thread's `THNANOSLEEP`;
- **scheduling latency:** `THREADY` → `THRUNNING`;
- **iteration time:** `THRUNNING` → next `THNANOSLEEP`;
- **message pattern:** `SND_MESSAGE` events sent while the control thread is running.

**Result** (`docs/evidence/traces/`; QEMU/KVM, not hardware):

| | Baseline DRAW | DRAW with gateway flood (2 × RR 10) |
|---|---|---|
| timer expiries in 2 s | 100 | 99 |
| period between expiries (min / median / max) | 19.32 / **20.000** / 20.81 ms | 15.80 / **20.000** / 24.20 ms |
| ready → running (median / max) | 72 / 296 µs | 11 / 1 017 µs |
| iteration (median / max) | 105 µs / 1.24 ms | 105 µs / 6.52 ms |
| messages per iteration | `/dev/arm` 1.0, interlock 0.2 | same |

**Reading the trace.** Expiries are about ±0.7 ms around 20 ms because the target clock tick is 1 ms (`pidin syspage=qtime`). In the 6.5 ms iteration under flood, the event list shows:
- the gateway's threads ran only on the *other* CPU;
- on the controller's CPU, the controller → `/dev/arm` → plant message chain ran in priority order, with no gateway thread in between;
- each kernel step took 100–600 µs, against about 105 µs for a *whole* normal iteration.

That points to the virtual CPU itself being slowed (host scheduling under nested virtualisation), not to QNX preempting the controller. This is our reading of the trace; it is not proven.

**Gotcha.** Run the decoder on the host (`traceprinter` ships with the SDP host tools) and copy only the `.kev` file. Trace files are large: 2 s gives 444 KB and about 28 000 lines.
