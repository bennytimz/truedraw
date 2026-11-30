# Timing report: controller loop, baseline vs AI-gateway CPU load

> **Environment: QEMU 8.2.2 with KVM on a laptop (i5-1155G7, 8 GB, Windows 11 + WSL2, Linux 6.6), guest 2 vCPU / 1 GB, QNX 8.0.0 x86_64.** Every number below is the behaviour of *that* emulated environment. None is a hard-real-time guarantee or a statement about physical hardware.

## What is measured

- **Controller loop:** SCHED_FIFO priority 20, 20 ms period, `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)` against absolute deadlines.
- **Lateness** is wake-up time minus deadline, sorted into 8 buckets. **Overrun:** the loop missed a whole period.
- **Target clock tick: 1 ms** (`pidin syspage=qtime`: `nsec_inc = 0x000f4240`). Timer expiries are serviced on ticks, so lateness below roughly 1–2 ms mostly reflects where the controller's start time falls relative to the tick. It changes from boot to boot and is **not** a load effect. The meaningful figures are **≥ 2 ms late** and **overruns**.
- **Window:** one complete preparation (about 17 s, about 870 ticks) of a real order through VERIFY_KIT → … → RELEASED, measured by `tests/target/test_ai.c` (F9).
- **Load:** the AI gateway (`gateway flood`) runs 2 spinning threads, enough to fill both vCPUs, as `gateway_t`. Modes:
  - SCHED_RR priority 10 with no budget;
  - SCHED_SPORADIC: priority 10 with a 20 ms budget every 100 ms, dropping to 5 when the budget is spent.
- Aggregated by `tools/timing_agg.py`. Raw lines: `runs/2026-11-29_f9_timing_before_prio.txt` and `runs/2026-11-29_f9_timing_after_prio.txt`.

## Results

### Before: Zone A at default priority 10 (4 runs: 3 repeats + `make judge`)

| Load | Windows | Ticks | Overruns (per window) | ≥ 2 ms late | ≥ 5 ms late | Order time | Interlock trips |
|---|---|---|---|---|---|---|---|
| none | 4 | 3474 | 0 (0,0,0,0) | 4 (0.12 %) | 1 | 17.31–17.43 s | 0 |
| RR 10, no budget | 4 | 3624 | **5** (1,4,0,0) | 70 (1.93 %) | 17 | **18.04–18.14 s** | 0 |
| SPORADIC 20/100 ms | 4 | 3472 | 3 (0,3,0,0) | 57 (1.64 %) | 28 | 17.30–17.45 s | 0 |

### After: Zone A base priority 15, interlock tick 24, journal writer 14 (3 runs)

| Load | Windows | Ticks | Overruns (per window) | ≥ 2 ms late | ≥ 5 ms late | Order time | Interlock trips |
|---|---|---|---|---|---|---|---|
| none | 3 | 2599 | 2 (0,2,0) | 9 (0.35 %) | 1 | 17.30–17.34 s | 0 |
| RR 10, no budget | 3 | 2604 | **0** (0,0,0) | 19 (0.73 %) | 6 | **17.34–17.37 s** | 0 |
| SPORADIC 20/100 ms | 3 | 2601 | **0** (0,0,0) | 25 (0.96 %) | 5 | 17.32–17.35 s | 0 |

In every window of both tables, all orders were released, no interlock trips occurred, and the safety outcome was unchanged.

## What we learned (and changed)

1. **F9 exposed a priority-design flaw.** The controller loop was SCHED_FIFO 20, but the other Zone A processes, *including the interlock's periodic safety evaluation* (a timer pulse with inherited priority), ran at the default priority 10. That is the same priority the untrusted gateway could hold. Under an RR-10 flood the preparation took about 4 % longer and the loop overran 5 times in 4 windows. The safety outcome never changed, but nothing guaranteed it.
2. **Fix:**
   - Zone A services start at base priority 15 (`td_start.sh`, `on -p`).
   - The interlock's periodic check runs at **24**, above the controller it supervises (`td_tick_timer(..., prio)`).
   - The journal writer runs at 14.
   - The gateway stays at priority 10 or below.

   Measured after the fix: **0 overruns in 6 loaded windows**, order time under load equal to baseline (within 0.4 %), and fewer ≥ 2 ms wake-ups under RR load (1.93 % → 0.73 %).
3. **SCHED_SPORADIC versus RR:** before the fix, sporadic was no better than RR on the tail (≥ 5 ms: 28 against 17). After the fix both are similar. With correct priorities, the budget matters less here because Zone A is above the gateway either way. This is reported as observed, not as an advantage of sporadic scheduling.
4. **Spikes without any load exist.** One unloaded window after the fix had 2 overruns. Earlier runs saw worst-case lateness from 6 ms to 48 ms, on different runs. These come from the environment, most likely the host scheduling the QEMU vCPU threads under WSL2. That is a hypothesis, not yet shown with a kernel trace.

## Observation: console and browser on the same laptop

With the bridge (`tools/bridge.py`), the console and a headless Chromium all running on the same host as QEMU, the controller recorded **24 overruns in 22 219 ticks**, a worst-case lateness of **112 ms** and a worst-case execution time of 67 ms. Without that host load, the F9 windows above showed 0–2 overruns per window. This is direct evidence that the host, not QNX, is the limiting factor in this setup. For the demo video and for timing evidence, run the console on a second machine, or capture timing with the console closed.

## The 67 ms execution / 112 ms lateness worst case: cause found, fixed where possible

The worst case above (and the "max exec" and "max late" the Cell screen showed) is a since-boot maximum over every
test. To find its cause, the controller now records where the **slowest tick** of a timing window spent its time:
- writing the log file;
- waiting for the state lock;
- IPC to the interlock and rules;
- `/dev/scale` reads;
- `/dev/arm` calls.

`tdctl reset-loop-stats OPERATOR`, also a console button, starts a new window. The since-start counters are never
reset, and each closed window is written to the controller log, so the full history survives a reset. Raw output:
`runs/2026-11-30_loop_probes.txt`.

| Finding | Evidence |
|---|---|
| **Synchronous log-file writes inside the real-time path.** `td_log` did `fflush` to the log file from the 20 ms SCHED_FIFO thread. The arm driver, plant and interlock did the same inside the requests the loop waits on. | One phase E tick took 15.3 ms, of which **14.8 ms was one log-file write**. During normal orders, one tick waited **106.3 ms in `/dev/arm`** (driver → interlock permit → plant, each logging synchronously before replying). |
| **Host stalls** (WSL2 reclaiming memory, other load on the laptop). | Whole-guest pauses of 150–600 ms seen in interlock trip logs under memory churn (`docs/evidence/phase-d-intermittent.md`). No guest code can remove these. |

**Fix:**
- **Asynchronous logging:** every Zone A process (controller, interlock, plant, arm driver, scale driver, rules) logs
  through a bounded queue drained by a SCHED_OTHER writer thread. Lines keep the time of the event.
- **Dropped lines:** if the queue is ever full, lines are dropped and counted (`ev=log_dropped`). The log is
  diagnostics; the journal is the durable record and was already written by its own thread.

**After the fix** (quiet host, same image):

| Window | Ticks | Overruns | Max exec | Max late |
|---|---|---|---|---|
| 2 × 6 normal orders | 10 761 | **0** | 11.8 ms (11.6 ms in `/dev/arm`) | 7.8 ms |
| Whole suite (phases C–F, 6 orders, interlock-loss test) | about 9 800 per controller lifetime | **1** | 8.9 ms | 31.2 ms |

**What remains:**
- **The 31 ms lateness** came from a tick whose own execution was short (8.9 ms). The thread was woken late: it was
  preempted, or the vCPU was paused by the host. It is not caused by the loop's own work.
- **Fixable inside the guest:** blocking log-file writes, now removed.
- **Not fixable inside the guest:** host stalls. They are why evidence runs should be done on a quiet host. The Cell
  screen explains this next to the loop numbers.

## Console on the same laptop: before / after the demo fix (controlled re-run)

The observation above was a single uncontrolled reading. It was re-measured with `tools/hostload.sh` (raw output: `runs/2026-11-29_hostload_console.txt`):
- three conditions, two runs each, interleaved A B C C B A;
- each run is 8 normal orders, all run to RELEASED;
- the controller's own loop counters are differenced per order.

| Condition | Ticks | Overruns (run 1 + run 2) | Ticks ≥ 5 ms late | Ticks 2–5 ms late | Orders released |
|---|---|---|---|---|---|
| A. Baseline: nothing else on the host | 13 847 | 6 + 1 = **7** | 13 | 15 | 16/16 |
| B. Console + browser, default host scheduling | 13 862 | 40 + 10 = **50** | 84 | 65 | 16/16 |
| C. Same load + the demo fix (`tools/demo_isolate.sh`) | 13 874 | 18 + 5 = **23** | 40 | 36 | 16/16 |

**The fix (no sudo):** every QEMU thread is pinned to host CPUs 0–2, and the bridge and browser run on CPUs 3–5 at nice 10:
```
tools/demo_isolate.sh && $(tools/demo_isolate.sh --prefix) python3 tools/bridge.py
```

**What it shows:**
- With the console on the same host, overruns went up about 7× (7 → 50).
- With the fix, they dropped by about half (50 → 23), but **not back to baseline**.
- Repeat runs of the same condition varied widely (40 vs 10; 18 vs 5), so these are directions, not precise ratios.
- Order completion time did not change (max 17.4–17.6 s), there were no interlock trips, and every order was released.
- The remaining interference is below what Linux can control: WSL2 is itself a Hyper-V VM, so its CPUs are shared with Windows.

**For the demo video:**
- Best: run the console on a second machine.
- Otherwise: use the fix above, close other applications, and state on screen that loop timing on a shared laptop is affected by host load.

A browser running on Windows (outside WSL2) is outside the reach of `taskset` and `nice`. It was not measured here.

## 3D twin: does rendering the 3D view disturb the 20 ms loop? (laptop, interleaved)

Method: `tools/hostload.sh <mode> 8` = 8 normal orders to RELEASED per run (about 7,000 controller ticks), runs interleaved
(baseline, console, console3d, edge3d, edge3d, console3d, console, baseline) so slow drift in the host affects every mode.
Raw output: `docs/evidence/runs/2026-11-29_hostload_3d.txt`. "Overruns" is the controller's own counter of late wake-ups.

| Mode | Run 1 overruns | Run 2 overruns | Ticks per run |
|---|---|---|---|
| baseline (nothing else) | 11 | 20 | ~6,940 |
| 2D console, headless Chromium | 10 | 74 | ~6,950 |
| 3D, headless Chromium, SOFTWARE WebGL (SwiftShader) | 133 | 143 (and 1 interlock trip) | 6,973 / 6,182 |
| 3D, Windows Edge, GPU rendering | 12 | 6 | ~6,930 |

What this says, without spin:
- **3D does cause overruns on the laptop when WebGL runs in software**: about 7-13x the baseline here, with a long tail in the lateness histogram (hundreds of ticks 2 ms or more late). Software GL burns the CPU cores QEMU shares. This is the worst case, not what a laptop with a working GPU does.
- **With GPU rendering (Edge) the 3D view was indistinguishable from baseline** in these two runs (12 and 6 against 11 and 20).
- **One interlock trip happened in the second software-GL run** (7 of 8 orders released, trips=1). The interlock is designed to trip on a late controller, so this is the safety path working under CPU starvation, but it is a real failed order caused by host load. It is kept, not hidden.
- **The 2D numbers are noisy**: 10 in one run, 74 in the other, with identical setup. Two runs per mode cannot separate that from real effect; do not read the 2D-vs-baseline gap as established.
- Phone (the page rendered on a phone over Wi-Fi via the read-only bridge; the laptop still runs QEMU and the bridge), 1 run x 8 orders each, raw in `docs/evidence/runs/2026-11-29_hostload_phone.txt`:
  - phone 2D: 0 overruns, 8/8 released, 0 trips (6,913 ticks; viewer confirmed remote for the whole run)
  - phone 3D: 0 overruns, 8/8 released, 0 trips (6,919 ticks; the phone's render loop reported rendering for the whole run)
  - 0 is inside the laptop baseline's run-to-run spread (11, 20), so this shows the phone adds no measurable load, not that it beats baseline. One run per mode.
- **Recommendation for the demo video:** show the 3D twin on the phone, or in a browser with GPU rendering; do not record with software WebGL on the laptop.

## Redesigned console ("The clean bench", 81e5e9b): does it add loop overruns? (laptop, interleaved)

Same method as above, 6 orders per run, clean image `81e5e9b`, order baseline, console, console, baseline.
Raw: `docs/evidence/runs/2026-11-30_hostload_redesign.txt`. The 2D Cell screen was open in headless Chromium on the laptop.

| Mode | Run 1 overruns / ticks | Run 2 overruns / ticks | Ticks ≥ 5 ms late (run 1, run 2) |
|---|---|---|---|
| baseline (nothing else) | 2 / 5,188 | 0 / 5,183 | 1, 1 |
| redesigned 2D console | 10 / 5,206 | 0 / 5,205 | 14, 10 |

- **No increase over the old console**: the old 2D console gave 10 and 74 overruns per ~6,950 ticks; the redesign gave 10 and 0 per ~5,200. Both are inside the old console's spread.
- **The console still adds load on the same host**: the ≥ 5 ms tail is about 10× the baseline in both console runs, and the overruns in run 1 come from that tail. This is the same host-sharing effect as before (Chromium and QEMU share the laptop's cores). The redesign added no continuous animation: the balance flicker runs only while weighing and is off under prefers-reduced-motion. Layout is fixed-width for live numbers, so updates do not re-flow the page.
- 6/6 orders released in every run, 0 interlock trips.
- The recommendation is unchanged: record the console on the phone (measured at 0 overruns on 2026-11-29) or on a second machine.

## Idle ticks: why can /dev/arm take ~30 ms, and interlock/rules IPC ~10–88 ms, when nothing is happening? (2026-11-30)

Raw: `docs/evidence/runs/2026-11-30_idle_tick_investigation.txt`; kernel trace `docs/evidence/traces/2026-11-30_idle_slowtick.kev`,
analysed with `tools/trace_slowtick.py`. Target: secure image, QEMU 8.2.2 KVM, 2 vCPU, 1 GB, laptop host (WSL2).

**New instrument: a guest-stall probe.** The controller starts one SCHED_FIFO priority-60 thread per virtual CPU, pinned to that
CPU with a runmask. Each one sleeps 1 ms in a loop. If a wake-up arrives more than 2 ms late, that CPU ran nothing for that long.
No guest thread runs above priority 60, so a gap that size means **the host paused the virtual CPU**. The controller matches each
slow tick, and each device or IPC call over 3 ms (`ev=slow_call ... guest_stall_ms=`), against these pauses. The Cell screen shows
the number of pauses in the window, the longest one, and how much of the slowest tick fell inside a pause.

Findings:
1. **The tens-of-milliseconds spikes are host pauses.** Two examples: a 30.19 ms /dev/arm call contained 21.8 ms of detected pause,
   and a 9.56 ms call contained 7.6 ms. The probe saw 17 to 229 pauses per 90–150 s idle window, the longest 14–41 ms. Their
   number tracks laptop activity (a headless browser rendering the 3D view raises it sharply), not anything in the guest.
2. **Part of the interlock/rules IPC cost was ours, and it is fixed.** Every Zone A server called `secpol_get_type_id()` on every
   message to check the sender's type. Measured on target: mean 94–106 µs, max 1.0–1.4 ms per call. The id is now cached per type
   name (`qnx/lib/td_server.c`). The worst idle-tick IPC time dropped from 10.4 ms to 0–0.3 ms in the following windows.
3. **The remaining 2–8 ms /dev/arm calls, with no detected pause, are slow CPUs, not priority inversion.** A kernel trace of an
   idle 9.5 ms iteration shows both CPUs busy almost all of it, with ordinary work: the controller, arm_resmgr, plant, rules and
   kernel calls. No competing process was found. Each thread simply took 5–10× its usual time, all at once. That pattern fits the host
   time-slicing the virtual CPUs in slices too short for a 1 ms probe to see. QNX message passing boosts a busy server to its client's
   priority (QNX 8.0 System Architecture, "Priority inheritance and messages" and "Server boost"). So the controller cannot be held
   up by a lower-priority client of the same resource manager.
4. **Tested and not supported:** "the network stack (io-sock, priority 21) pre-empts Zone A because the console streams telemetry".
   With the bridge stopped, the idle windows were not cleaner. One was the noisiest seen, with 126 pauses.
5. Handlers are fast. `slow_handler` logging in the plant, interlock and rules (threshold 2 ms) and `slow_status` in /dev/arm found
   no handler over 2 ms that was not inside a slow period of the whole guest.

**Reset window, made clean.** The window used to reset from the console's server thread, partway through a tick. It now resets
at the next tick boundary, inside the loop. That reset also clears the worst-tick breakdown and the window's pause counters, and
writes the closed window to the controller log (`ev=loop_stats_reset ... worst_stall_us= guest_stalls= max_stall_us=`). For a
clean recording: close other laptop applications, press Reset window, wait, then read the figures, which include the window age.

**A bug in our own instrument (found from a screenshot, fixed).** At first, the pause overlap for the slowest tick was looked up
when the console asked. The ring holds 64 pauses per CPU, so on a noisy host (1,619 pauses in 600 s) the pause behind a 32 ms tick
had already been overwritten. The console then said "no host pause detected" for that tick, which was false. The overlap is now
settled 100 ms after the tick, while the ring still holds it.

**Limits.** The probe only sees pauses of 2 ms or more on one CPU; shorter time-slicing is invisible to it, and so is a pause that
hits both CPUs exactly in step. The probe costs one wake-up per ms per CPU. In the traced slow iteration the probe threads used
about 1–1.5 ms per CPU over 9.5 ms, because every thread was slowed. These are laptop observations in a nested virtual machine
(Hyper-V, KVM, QNX), not properties of QNX on hardware.

## Limits

- Few windows: 3 or 4 per mode. These are observations, not statistics; no percentiles are claimed.
- Lateness is measured by the loop itself. A kernel-trace cross-check (2 s windows, `docs/codelab/step5-tracing.md`) agrees: median period 20.000 ms, expiries within about ±0.7 ms at baseline. Under flood, one 6.5 ms iteration shows the controller's message chain running slowly in priority order, with no gateway thread on that CPU. That is consistent with host vCPU contention.
- The 1 ms tick bounds the resolution. A finer `ClockPeriod` has not been tried.
- Nested virtualisation: Hyper-V (WSL2), then KVM, then QNX. Host load during the runs was not controlled beyond closing other applications.
