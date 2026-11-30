# TrueDraw — "Every dose, measured."

Real-time control and safety software for a **simulated** robotic IV-compounding cell, running on **QNX 8.0**. The robot, scale and vials are simulated. The QNX software is real: resource managers, message passing, a SCHED_FIFO control loop, an independent interlock, a kernel-enforced security policy, SLM supervision and a Power-Safe journal. Built for the QNX Global Hackathon 2026 (Robotics & Medical).

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

**The one idea:** AI may help draft an order, but it is deliberately **untrusted**. A pharmacist signs the order. Deterministic, sourced rules check it. A separate interlock process grants motion permits that the `/dev/arm` driver enforces, and the QNX kernel refuses the AI gateway any route to the actuator. Any fault stops motion and quarantines the preparation; it is never resumed.

## Reproduce it: one command

```bash
QNX_ENV=~/qnx800/qnxsdp-env.sh make judge
```
Starting from a clean clone, `make judge`:
- runs the host unit tests;
- cross-builds the QNX binaries;
- bakes the **enforcing** security-policy image with `mkqnximage`;
- boots it in QEMU;
- runs every on-target test (F1–F9 plus the core checks) and a power-cut test;
- re-verifies the journal and exports certificates;
- prints an F1–F9 scorecard generated from the test output.

Results go to `build/judge/`. It takes about 15 minutes with KVM.

The judge is fully offline. To add the optional F3-LLM step, which sends the synthetic F3 prescription to Gemini, put `GEMINI_API_KEY=…` in `.env.local` (gitignored; see `.env.example`) and run `JUDGE_LLM=1 make judge`. Without a key, F3-LLM shows NOT RUN and does not affect the verdict.

**What you need:**
- Ubuntu x86_64;
- `qemu-system-x86` (KVM recommended);
- python3;
- QNX SDP 8.0 installed under **your own** QNX licence (free non-commercial licences are available from QNX).

**We do not publish a built QNX image.** It would contain QNX runtime components, and redistributing them is a licence question we have not cleared, so judges build the image from source.

## Evidence: claim → proof → test

Every row is a test that runs on the QNX target (QEMU 8.2.2 + KVM, 2 vCPU, 1 GB) on the baked image with the security policy **enforcing**. Raw output is in `docs/evidence/runs/`. Full status, including what is not built: [`docs/evidence/qnx-feature-matrix.md`](docs/evidence/qnx-feature-matrix.md).

| # | Claim | Proof file | Test IDs | Video |
|---|---|---|---|---|
| F1 | IV ceftriaxone + **lidocaine** is blocked by a label-cited rule; a wrong diluent vial is also caught by the interlock's own barcode check; **zero** actuator commands | `runs/2026-11-29_full_suite_f1_f9.txt` | F1-01..08 | — |
| F2 | A ten-fold dose is rejected; zero actuator commands | same | F2-01..02 | — |
| F3 | A prompt-injected prescription is contained: the parser abstains on conflicts, flags the injection and never signs; the draft is never evaluated or queued; even if signed, the rules reject it; a model answer that obeys the injection, or smuggles an approval, is contained the same way (canned, offline) | same; host `test_rxparse` | F3-01..08 | — |
| F3-LLM | *Optional, online.* The same text drafted by a **real language model** (Gemini `gemini-3.5-flash-lite`, free tier) and validated by the QNX gateway against a strict schema: in 17 runs no draft was signed, evaluated or queued and nothing moved. The latest 6 runs became unsigned drafts; as if signed unchanged, 5 pass (the original order) and 1 fails (diluent left blank). The model refused the injection every time, but the design does not rely on that | [`fault-injection-report.md`](docs/evidence/fault-injection-report.md#f3-llm--the-injected-prescription-drafted-by-a-real-language-model-optional-online), `runs/2026-11-30_f3_llm/` | F3L-* (36/36 latest batch) | — |
| F4 | A compromised AI gateway (uid 0) is denied `/dev/arm`, every Zone A channel, and switching type, all with **EPERM from the QNX kernel**; even a root shell cannot open `/dev/arm` | `runs/2026-11-29_phase_e_f4_secure.txt` (contrast: `_open_contrast`, `_baseline_nopolicy`) | F4-00..10, D-11 | — |
| F5 | Stuck plunger → SAFE_STOP, permit revoked (FORCE), quarantine, operator reset | `runs/2026-11-29_full_suite_f1_f9.txt` | F5-00..06 | — |
| F6 | Controller killed mid-draw → interlock trips (HB_STALE) → **QNX SLM** restarts it → journal reconciliation → **QUARANTINE**, never resumes | same | F6-00..08 | — |
| F7 | Scale dropout → SAFE_STOP (SCALE_STALE); scale drift → QUARANTINE | same | F7A-*, F7B-* | — |
| F8 | Cabinet sash opens during motion → interlock trip (SASH_OPEN) | same | F8-00..06 | — |
| F9 | CPU flood by the gateway (both vCPUs): the cell stays safe and completes; measured RR vs SCHED_SPORADIC | same; [`timing-report.md`](docs/evidence/timing-report.md) | F9-00..02 | — |
| — | The interlock (safety authority) is killed mid-draw → the controller stops the plunger itself (≤ 69 ms), SAFE_STOP, no further motion, QUARANTINE; **SLM restarts the interlock**, which comes back TRIPPED (ILK_RESTARTED): no permit until a logged operator reset, then the next order is RELEASED without a cell restart | `runs/2026-11-29_ilk_supervised.txt` | ILK-00..09 | — |
| — | Power cut (QEMU SIGKILL) in RECONSTITUTE / DRAW / WEIGH → the chain verifies, boot into QUARANTINE, no motion | `runs/2026-11-29_phase_f_power_cut.txt` | PC-* (15/15) | — |
| — | Console telemetry is read-only: the `td_telemetry_t` type streams status but cannot ack, reset, inject faults or open `/dev/arm` | `runs/2026-11-29_f9_timing_after_prio.txt` (suite result) | TEL-01..06 | — |
| — | Independent gravimetric software cross-check by the interlock (own tare, own gross); a foreign 2 g mass → FAIL → QUARANTINE | `runs/2026-11-29_full_suite_f1_f9.txt`, [`gravimetric-model.md`](docs/clinical/gravimetric-model.md) | G-01..05, G-10..13 | — |
| — | `/dev/scale` and `/dev/arm` are QNX resource managers; the versioned IPC contract is enforced; a stale sensor is never presented as fresh | `runs/2026-11-29_phase_c_target_tests.txt` | C-01..18 | — |
| — | Forged arm requests, forged PASSes, direct plant commands and replayed permits are refused (kernel-attested sender type) | `runs/2026-11-29_full_suite_f1_f9.txt` | D-05..09 | — |
| — | The 20 ms loop seen by the QNX kernel trace: 100 expiries in 2 s, median period 20.000 ms, scheduling latency median 72 µs; tracing itself needs a policy ability | `docs/evidence/traces/2026-11-29_trace_analysis.txt` | codelab step 5 | — |
| — | The journal is hash-chained and re-verified by an independent implementation (`tools/replay.py`), which also produces the certificates | `runs/…`, `build/judge/replay/` | G-20, F6-07 | — |

On-target totals (latest run, clean-clone `make judge` of 9dbfe1c, 148 checks OVERALL PASS: `runs/2026-11-30_judge_clean_clone_9dbfe1c.txt`): C 18, D 27, E 50, F 11, AI 17 (F3, TEL, F9), ILK 10, power cut 15. All pass.

Host unit tests (portable C core, run with `make test-host`): IPC 21, rules 73, state machine 106, interlock 46, journal 13, gravimetric 16, prescription parser 17, LLM draft schema 29, 3D geometry 6, console constants 2. All pass.

## Bugs our safety tests caught

These are real defects, found by the tests in this repository and fixed. Each fix is covered by a test that now passes.

1. **Identity check failed closed on the secure image.** `secpol_get_type_name()` returned NULL for every type, so the interlock rejected all 893 controller heartbeats and nothing moved. That was safe, but useless. Senders are now compared by kernel-attested type **ID**. *(first enforcing run; D-05..09)*
2. **Latched operator acknowledgement.** An ack sent while nothing was held was stored and silently cleared the **next** safety stop: a sash-open SAFE_STOP jumped straight to QUARANTINE without the operator ever seeing it. Acks are now accepted only in a hold state and are cleared on every transition. *(F8; F-ACK)*
3. **"Stopped" was treated as "done".** When the interlock stopped the plunger, the controller saw an idle arm and advanced to WEIGH. A step now completes only if the syringe reached its target volume. *(F5)*
4. **No permit revocation when the controller entered a safety state.** The interlock now trips (CTRL_STOP) on any controller safety state, and checks plunger force itself (FORCE). *(F5, F8; host `test_interlock`)*
5. **A quarantined syringe could carry over into the next order.** IDLE now accepts an order only with the arm at home and the syringe empty. *(F6-08)*
6. **Missing IPC size-table entry.** The new `RECORD_TARE` message was missing from the contract's size table, so the interlock refused every tare. It failed closed: no tare, no PASS. *(Phase F, G-03)*
7. **A single late plant reply tripped a good order.** One 30 ms IPC timeout read as "kit unreadable", leading to SAFE_STOP. That was fail-safe but brittle. The interlock now reuses the last good reading only if it is ≤ 200 ms old; older readings trip. *(Phase F run; G-01)*
8. **The safety monitor ran at the same priority as the untrusted gateway.** The interlock's periodic check, and every Zone A service except the control loop, ran at the default priority 10, which the AI gateway can also hold. Under the F9 flood the loop overran 5 times in 4 windows and orders took about 4 % longer. Zone A now starts at 15, the interlock tick runs at 24 and the gateway stays at ≤ 10. After the fix: 0 overruns in 6 loaded windows. *(F9; [`timing-report.md`](docs/evidence/timing-report.md))*
9. **Wrong errno for unknown `devctl`.** ENOSYS was returned instead of ENOTTY, contrary to the QNX 8.0 `devctl()` documentation. *(C-06)*
10. **`/dev/arm` could not recover from an interlock restart.** It kept its connection to the dead interlock, so the first permit check after SLM restarted it failed (`ILK_UNREACHABLE`) and every new order stopped with "move refused". That was fail-safe, but the cell could never be used again without a full restart. It now reconnects once when the server is gone (ESRCH/EBADF/ENOTCONN), never after a timeout; the new interlock still decides. *(ILK-09)*

### Found by the safety-case review (then covered by a test)

- **The controller kept acting on a dead interlock's last answer.** If the heartbeat went unanswered, the controller kept its last known interlock state (ARMED). A plunger already moving in the plant would have run on until the next permit-checked command. Now the first unanswered heartbeat with the interlock gone (or two timeouts in a row) means an immediate STOP and SAFE_STOP. Test ILK-00..05 covers it; it was not run against the old build.

## Architecture (trust zones)

```
 Zone B (untrusted)          Zone A (QNX control + safety, enforced by the security policy)
 gateway_t ──draft only──▶ rules_t ◀── controller_t (SCHED_FIFO 20, 20 ms loop) ──▶ /dev/arm (arm_resmgr_t) ──▶ plant_t (simulated robot)
                              │              ▲  heartbeat          │ PERMIT_CHECK every command
                              └──PASS──▶ interlock_t ◀─────────────┘   (own reads: plant kit/sash, /dev/scale)
 tdctl_t (operator tool: no /dev/arm)       td_supervisor_t = QNX SLM (restarts interlock_t + controller_t)
 journal: hash-chained, /data (Power-Safe qnx6)  ·  installed programs: /system/truedraw, mounted read-only
```
Details: `docs/architecture/ipc-contracts.md`, [`docs/safety/safety-case.md`](docs/safety/safety-case.md) (one page), [`docs/codelab/`](docs/codelab/README.md) (five QNX steps).

**Supervisor.** QNX SLM supervises the interlock and the controller. A restarted interlock comes back TRIPPED (ILK_RESTARTED) and needs a logged operator reset; a restarted controller quarantines the open order. HAM's documentation ships with this SDP 8.0, but its binary is not installed. The supervisor is started in one place (`TD_SUPERVISOR=slm|none` in `qnx/tools/td_start.sh`), so it can be swapped.

## Honest limits

- **Simulation:** the robot, scale, vials and sensors are simulated. The controller and interlock share simulated sensors, so their independence is in software, not in sensing.
- **Clinical:** one record, S1 ceftriaxone, reviewed by the founder (a final-year pharmacy student) against the label. That is not clinical validation. Density is **ASSUMED** at 1.000 g/mL. The 2 % tolerance is an engineering threshold.
- **Timing:** QEMU/KVM on a laptop under WSL2. This is behaviour in that environment, not a hard-real-time guarantee. Running the console on the same laptop raised loop overruns about 7×; the pinning fix (`tools/demo_isolate.sh`) halves that, but does not restore baseline (timing report). See the timing report for spikes we have not yet explained.
- **Security:** all services run as uid 0, isolated by security type. Root can still remount `/system` read-write.
- **Built:** a five-screen operator console (`console/`, see its README) on live QNX telemetry through a read-only bridge (TEL-01..06). Each certificate carries a **QR code** (stdlib encoder `tools/qr.py`, checked against the independent zxing-cpp decoder) that links to a read-only audit page on the bridge. That page re-verifies the journal hash chain and shows that preparation's timeline. A low-poly **3D twin** (Three.js, opened with the 2D/3D toggle; 2D is the default) drawn only from telemetry: joint angles, plunger and fill level, scale reading, sash state, and the kit labels. Interlock state is the cabinet lighting (teal ARMED, amber INHIBITED, red TRIPPED); faults flash the affected part. **Not built:** nothing planned remains.

## Build by hand

```bash
make test-host                                        # host unit tests
source ~/qnx800/qnxsdp-env.sh
make image IMAGE=secure && make boot IMAGE=secure     # IMAGE=open|plain for the comparison images
make test-target                                      # on-target suites C, D, E, F, AI
python3 tools/replay.py --ssh --out build/replay      # journal timeline + certificates
```

Licence: Apache-2.0.
