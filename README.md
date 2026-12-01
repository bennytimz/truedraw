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

### Platform: exactly what this was built and tested on

| | |
|---|---|
| **QNX** | QNX Software Development Platform **8.0.0** (SDP 8.0, no 8.0.x patchsets installed). The target reports `QNX truedraw 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64`. |
| **Target** | **x86_64** QNX image built with `mkqnximage --type=qemu --arch=x86_64 --secpol=secure`, run in **QEMU 8.2.2 with KVM** (`-enable-kvm -cpu host`), 2 vCPU, 1 GB RAM. Without `/dev/kvm`, `qnx/image/run-qemu.sh` falls back to TCG (`-cpu Haswell-noTSX,-avx2`): slower, and not used for the timing figures. |
| **Toolchain** | **`qcc -Vgcc_ntox86_64`**, which drives **GCC 12.2.0** (`ntox86_64-gcc (QNX8.0.0-…) 12.2.0`). Flags: `-std=gnu11 -Wall -Wextra -Werror -O2`, linked with `-lsecpol` (`Makefile`). |
| **Host** | Ubuntu 24.04.3 LTS x86_64 (on WSL2, nested KVM), host gcc for the unit tests (ASan + UBSan), python3 (standard library only); Node 18 or 20+ only for the optional console (22+ for `tools/shoot.mjs`). |

### Step by step, with a free QNX licence

1. **Licence and SDP:** create a myQNX account at qnx.com, obtain a free non-commercial QNX licence, install the QNX Software Center, and use it to activate the licence and install **QNX SDP 8.0** into `~/qnx800`, the default location. For another location, pass `QNX_ENV=/path/to/qnxsdp-env.sh`.
2. **Host packages** (Ubuntu terminal):
   ```bash
   sudo apt install build-essential qemu-system-x86 python3 openssh-client git
   ls -l /dev/kvm            # KVM recommended; your user needs read/write access (usually the kvm group)
   ```
3. **Clone and judge** (Ubuntu terminal; about 15 minutes with KVM):
   ```bash
   git clone <this repository> truedraw && cd truedraw
   QNX_ENV=~/qnx800/qnxsdp-env.sh make judge
   ```
   The judge creates a local ssh key for the VM (`~/.ssh/truedraw_qnx`, used only for `127.0.0.1:2222`). Port 2222 must be free: stop any other QNX VM first. The verdict is `OVERALL: PASS` or `FAIL` at the end, with the details in `build/judge/`.
4. **Look around on QNX yourself** (optional): `make boot`, then `make qnx-proof` prints `uname -a` and the running TrueDraw processes from the target. Use `ssh -i ~/.ssh/truedraw_qnx -p 2222 root@127.0.0.1` for a shell.
5. **Console** (optional): `cd console && npm install && npm run build && python3 ../tools/bridge.py`, then open http://127.0.0.1:8080/.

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

## Evidence of QNX use

Where each QNX facility is used, so it can be checked in the source and on the target. All of it is exercised by `make judge` on the enforcing image.

| QNX facility | Files and functions | How to see it work |
|---|---|---|
| **Message passing** (`MsgSend`/`MsgReceive`/`MsgReply`/`MsgError`, `name_attach`/`name_open`, pulses) | Versioned contract `shared/ipc/td_ipc.h` (+ `docs/architecture/ipc-contracts.md`); client `td_send()` in `qnx/lib/td_qnx.c` (`MsgSend` with a `TimerTimeout` budget); server `td_server_receive()` in `qnx/lib/td_server.c`; replies in `qnx/rules/rules.c`, `qnx/interlock/interlock.c`, `qnx/plant/plant.c`, `qnx/controller/controller.c` | C-01..18 (contract, sizes, timeouts), D-05..09 (forged and replayed messages refused) |
| **Resource managers** | `/dev/arm`: `qnx/drivers/arm/arm_resmgr.c` (`io_devctl()`; every MOVE/PLUNGER asks the interlock with `TD_MSG_PERMIT_CHECK` before reaching the plant). `/dev/scale`: `qnx/drivers/scale/scale_resmgr.c`. Both use `iofunc_func_init()` + `secpol_resmgr_attach()` | C-*, D-*, F1-*; `make qnx-proof` lists `arm_resmgr` and `scale_resmgr` |
| **Security policy** (secpol) | Policy source `qnx/image/secpol/truedraw.pol` (types, `channel_connect`, `allow_attach`; compiled with `secpolcompile` in `qnx/image/build-image.sh`); kernel-attested sender identity `td_sender_is()` in `qnx/lib/td_server.c` (`_msg_info.type_id` against `secpol_type_id()`); services launched with `on -T <type>` in `qnx/tools/td_start.sh`; the attack in `qnx/gateway/gateway.c` (`attack`) | F4-00..10: EPERM from the kernel for the gateway on `/dev/arm` and every Zone A channel (`runs/2026-11-29_phase_e_f4_secure.txt`, with open-image and no-policy contrasts) |
| **SLM** (System Launch and Monitor) | `slm_component()` in `qnx/tools/td_start.sh` writes the SLM configuration; SLM runs as `td_supervisor_t`, whose policy lets it give its children only the types `interlock_t` and `controller_t` (`settypeid`) | F6-00..08 (controller killed, restarted, quarantined), ILK-00..09 (interlock killed, restarted TRIPPED) |
| **Power-Safe journal** | `/data` is the image's qnx6 (Power-Safe) partition; `td_journal_append()` in `core/td_journal.c` (hash chain); `journal_writer()` in `qnx/controller/controller.c` does `write()` + `fsync()` off the control loop; recovery `ev=recover` in `tick()` | PC-* (15/15: QEMU SIGKILLed mid-preparation, boots into QUARANTINE), F6-07; independent re-verification by `tools/replay.py` |
| **SCHED_FIFO control loop** | `main()` in `qnx/controller/controller.c`: `pthread_setschedparam(SCHED_FIFO, 20)`, 20 ms period with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`, overrun and lateness histogram per window; interlock tick at FIFO 24 in `qnx/interlock/interlock.c`; `SCHED_SPORADIC` flood in `qnx/gateway/gateway.c`; stall probe pinned with `ThreadCtl(_NTO_TCTL_RUNMASK)` | F9-00..02; [`timing-report.md`](docs/evidence/timing-report.md); the Cell screen's loop panel |
| **Kernel event tracing** | `tracelogger` under its own type `td_trace_t` and `traceprinter` ([`docs/codelab/step5-tracing.md`](docs/codelab/step5-tracing.md)); analysis by `tools/trace_loop.py` and `tools/trace_slowtick.py` | Raw traces `docs/evidence/traces/*.kev`, analysis `docs/evidence/traces/2026-11-29_trace_analysis.txt` |
| **Image** | `qnx/image/build-image.sh` (`mkqnximage`, programs baked into a read-only `/system`, autostart) | `make image IMAGE=secure && make boot` |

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
make qnx-proof                                        # uname -a + TrueDraw processes, from the target
```

## How it was built

Developed with Claude Code as an AI pair-programmer; the concept, clinical decisions, safety requirements and reviews are by Ayomide Oluwadare.

## Licence

Apache-2.0 (`LICENSE`). Third-party fonts and libraries, with their licences: [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
