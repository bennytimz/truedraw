# The intermittent phase D failure: explained and fixed

Status: **root-caused, fixed, verified** (2026-11-29). This was the one unexplained failure in the evidence
(`runs/2026-11-29_joints_full_suite_FIRST_RUN_D01_FAIL.txt`). It is now explained. The fix also uncovered a second,
related weakness, which is fixed too.

## Symptom

During the first full run after the joint-model change, D-01, D-03 and D-04 failed. The interlock tripped during
RECONSTITUTE on a normal order, so the order never reached RELEASED. The host was busy (npm install and tsc) at the
time. The trip reason was not captured, because the suite's closing restart wiped the log. It was not reproduced in
6 later runs, including one with 6 busy-loop processes saturating the CPUs.

## Making the failure explain itself

Two changes, kept permanently:

- **Failure logs:** `make test-target` prints the target logs on any failure, before the restart (added earlier).
- **Trip log:** the interlock's `trip` log line now records the inputs that tripped it: controller heartbeat age, scale
  validity and age, plant-read age, sash, plunger, force and the controller's safety flag.

## Reproduction

Phase D was run under different kinds of host load (a stress script; every run's output is in `runs/2026-11-29_phase_d_memory_churn.txt`):

| Host load while phase D runs | Runs | Failed |
|---|---|---|
| npm-like (copy node_modules, tsc, vite build in a loop) | 4 | 0 |
| disk I/O (1.5 GB writes with fsync in a loop) | 4 | 0 |
| steady memory pressure (4 GB held and touched; WSL2 VM has 5.8 GB, QEMU guest 1 GB) | 4 + 6 | 1 (the first run, while the 4 GB were being allocated) |
| **memory churn** (allocate and touch 4 GB, free, repeat every few seconds) | 6 | **2 + 1 follow-on** |

The failures under memory churn had the same signature as the original. The new trip log gave the cause:

```
ev=trip reasons=SCALE_STALE ... hb_age_ms=175 scale_valid=0 scale_age_ms=165 plant_age_ms=183 ...
ev=trip reasons=SCALE_STALE|HB_STALE ... hb_age_ms=368 scale_valid=0 scale_age_ms=161 plant_age_ms=378 ...
```

The follow-on failure is expected. The run after a failed run finds the failed order still open in the journal, and
boots into QUARANTINE. That is the designed recovery, not a separate fault.

## Root cause

- **The stall:** when the Windows/WSL2 host reclaims memory, the QEMU process stalls. The whole QNX guest stops for
  about 150 to 400 ms. Every reading is old at once: the heartbeat, the plant reads and the scale.
- **Why a 150 ms stall tripped:** one scale read missed the scale driver's 100 ms plant budget. The driver then marks
  the sample **STALE**, meaning "latest read failed; the value is the last good sample".
- **The interlock was stricter than its own rule:** it tripped on **any** sample that was not VALID, even though:
  - its documented freshness limit is `max_scale_age` = 500 ms, and the sample was only 165 ms old;
  - its plant reads already used bounded freshness (they reuse the last good read for up to 200 ms).
- **Result:** a single late read during a short stall tripped a healthy preparation.

A stall above 300 ms (the second trace, `hb_age_ms=368`) correctly trips on **HB_STALE**. The interlock cannot tell a
stalled controller from a dead one, and stopping is the right answer. That is not a bug and is not changed.

## Fix 1: one freshness rule for the scale

- **Supervision:** a STALE sample is accepted while the age of the last good sample is at most 500 ms. A driver
  **FAULT** (at least 3 consecutive failed reads) or an unreadable driver still trips at once.
- **Arming** still requires a **VALID** sample.
- **Weighing:** the tare and gross reads still require a **VALID** sample.
- **Transparency:** the interlock counts every tolerated STALE sample, and the trip log reports the count
  (`scale_stale_tolerated`).

## Fix 2, found while testing fix 1: the safety monitor must not wait on a sensor

- **What fix 1 exposed:** with a **dead** load cell (F7a), the interlock now kept reading the scale for several ticks.
  Each read blocked its single server thread for up to 100 ms, so the controller's heartbeats went unanswered. The
  controller stopped (SAFE_STOP) with "interlock heartbeat not answered" instead of the scale fault. The outcome was
  still safe, but a safety monitor that goes deaf because a sensor died is a real weakness.
- **The fix:** a **sensor sampler thread** in the interlock (priority 23, between its tick at 24 and the controller at
  20). It reads plant status and kit barcodes every 25 ms on its own connections, and keeps each last good reading with
  a timestamp. Supervision only checks ages, so it never blocks. Heartbeats are always answered.
- **Scale load:** `/dev/scale` serves one read at a time. The sampler reads the scale only while ARMED, every 50 ms (the
  old supervision rate). The first version sampled it always, at 40 reads per second. During phase C's deliberate
  dropout test that starved the controller's start-up self-test for 10 s, and the controller booted to FAULT. The
  full suite caught it, and it is fixed.

## Verification

- **Full on-target suite:** passed 3 times in a row after the fix (C, D, E, F, AI and ILK all PASS). `make judge`
  results are in `runs/`.
- **F7a** (dead load cell) again stops on the scale path, not on a heartbeat timeout.
- **Phase D under memory churn after the fix** (`runs/2026-11-29_phase_d_memory_churn.txt`): 8 runs, 6 passed and 2
  tripped. Both trip logs show an input beyond its documented limit:
  - **Run 4:** `hb_age_ms=608`, against a 300 ms limit. The whole guest stalled for more than half a second.
  - **Run 5:** `plant_age_ms=252`, against a 200 ms limit, with the heartbeat fresh at 4 ms. The plant process was
    frozen, and the interlock must treat a frozen plant as a dead one.

  Neither trip is the spurious kind this document fixes: before the fix, the interlock tripped with every input inside
  its limits (heartbeat 175 ms, scale 165 ms old). The test failures after a trip are the expected follow-on: the next
  boot finds the failed order still open in the journal and goes to QUARANTINE.
- **Why the limits stay:** making the stress runs pass would mean loosening safety limits, so the limits are unchanged.

## Residual risk (stated, not hidden)

- **Long stalls still trip, by design:** a host stall long enough to make the controller heartbeat older than 300 ms
  trips the interlock with HB_STALE. That is correct fail-safe behaviour.
- **Record on a quiet host:** an 8 GB laptop under memory pressure can produce such stalls. Record demos and evidence
  with nothing memory-hungry running next to QEMU.
- **QEMU timing is not hardware timing:** QEMU/KVM timing is emulator behaviour and gives no hardware guarantee.
