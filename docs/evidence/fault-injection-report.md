# Fault-injection report

Faults are injected into the **simulated** plant during a real preparation on the QNX target.
Target: baked secure image (security policy enforcing), QNX 8.0.0 x86_64 under QEMU 8.2.2/KVM, 2 vCPU, 1 GB.
Test code: `tests/target/test_phase_e.c` (`faults()`). Raw output: `runs/2026-11-29_phase_e_faults.txt`.
Repeatability: 5 consecutive `make target`/`make test-target` runs on 2026-11-29, all 41/41.
The latencies are QEMU observations. They are upper bounds that include the test's 5 ms polling, not hardware guarantees.

Every case checks the same seven points:

| Check | What it requires |
|---|---|
| -00 | The cell starts clean. |
| -01 | A valid order reaches the injection state with the interlock ARMED. |
| -02 | The controller ends up in the expected safety state, for the stated reason. |
| -03 | The interlock is TRIPPED (permit revoked) with the expected reason. |
| -04 | The arm has stopped, no further command reaches the plant for 1 s, and the controller stays stopped (no auto-resume). |
| -05 | After the operator ack, reconciliation QUARANTINES the partial preparation. |
| -06 | The interlock stays TRIPPED until an operator reset, then returns to INHIBITED (not ARMED). |

## F5 — stuck plunger (occlusion)

| | |
|---|---|
| **Injected** | `tdctl plunger stuck` on entering DRAW. The plant's plunger stops advancing and its force reads 45 000 mN (SYNTHETIC). |
| **Detected by** | Either of two paths, whichever samples first: the controller or the interlock's own plant read, both against the same limit (force > 20 000 mN, `TD_PLUNGER_FORCE_LIMIT_MN`). |
| **Response** | SAFE_STOP. The permit is revoked: the interlock trips on FORCE, or on CTRL_STOP when the controller reports SAFE_STOP. |
| **Recovery** | The preparation is quarantined. The interlock needs an operator reset. |
| **Observed** | All three outcomes occurred across the runs: "plunger force 45000 mN > 20000 mN", "interlock tripped", and "plunger stopped short: 9600 of 50000 uL". Detection took ≤ 381 ms after injection, measured from DRAW entry; the plunger command starts after the move to the diluent vial. |
| **Common cause** | Both force checks read the same simulated force sensor. They are independent software checks, not independent sensors. |

## F7A — load-cell dropout during motion

| | |
|---|---|
| **Injected** | `tdctl scale-fault dropout` during RECONSTITUTE. The plant stops answering scale reads. |
| **Detected by** | The **interlock** alone. Its own /dev/scale read goes STALE, so it trips on SCALE_STALE and sends STOP to the plant. The controller does not read the scale during RECONSTITUTE. |
| **Response** | The controller's next command is refused by /dev/arm (EPERM), giving SAFE_STOP "permit revoked by interlock". |
| **Observed** | Detection ≤ 136 ms. Recovery quarantined the preparation, then the interlock was reset. |

## F7B — load-cell drift (reading still flagged VALID)

| | |
|---|---|
| **Injected** | `tdctl scale-fault drift 100000` (0.1 g/s, SYNTHETIC) on entering DRAW. |
| **Why freshness is not enough** | Every reading is VALID and fresh, so neither the interlock's freshness check nor a single reading can see the drift. |
| **Detected by** | The **controller's weighing stability check**. After settling it samples every tick for 500 ms and requires max − min ≤ 20 mg. That is an engineering threshold; plant noise is ±2 mg. |
| **Response** | QUARANTINE "scale unstable/drifting". The interlock trips on CTRL_STOP. |
| **Observed** | "spread 20187 ug > 20000 ug: quarantined". The preparation is never released. |
| **Limit** | A drift slower than about 40 mg/s would pass this check. The independent mass cross-check (±2 % of the fluid mass, an engineering threshold) is then the remaining barrier, and a slow drift within tolerance would not be detected. |

## F8 — sash opens during motion

| | |
|---|---|
| **Injected** | `tdctl sash open` during RECONSTITUTE. |
| **Detected by** | The **interlock** (its own plant read: SASH_OPEN). It trips and sends STOP to the plant. |
| **Response** | SAFE_STOP. The reason is "interlock tripped" or "permit revoked by interlock", depending on which the controller sees first. |
| **Observed** | Detection ≤ 82 ms. The preparation was quarantined. Motion is not re-armed until the sash is closed and an operator resets the interlock. |

## F6 — controller crash during a draw (supervised restart, journal, quarantine)

| | |
|---|---|
| **Injected** | `slay -s KILL controller` while the plunger is drawing (about 12 mL into the syringe). |
| **Detected by** | The **interlock**: controller heartbeat older than 300 ms gives HB_STALE. It trips and sends STOP to the plant. Observed trip ≤ 247–329 ms after the kill. |
| **Supervisor** | **QNX SLM** (System Launch and Monitor, `/system/truedraw/bin/slm`). It restarts the controller after an abnormal exit (back-off 1 s, at most 10/min) and launches it as `controller_t` (`<SLM:type>`). Observed restart ≤ 1.05 s. SLM's own type `td_supervisor_t` may only spawn `controller_t`; its abilities were taken from `secpolgenerate`. |
| **Why not HAM** | The HAM documentation ships with this SDP, but no `ham` binary, `libham` or `<ha/ham.h>` is installed. SLM is installed and documented for QNX 8.0. HAM can replace it later if the package is installed. |
| **Recovery** | The restarted controller opens its journal (`/data/var/truedraw/journal/controller.jnl`, on the Power-Safe qnx6 `/data`). It verifies the hash chain and finds ORD-F6 open (`begin`, no `end`, last state DRAW). It goes FAULT, then **automatic reconciliation with no motion**: the journal's last state is compared with the plant's station and syringe volume. Then it goes to QUARANTINE, which needs an operator. |
| **Never resumes** | No motion command reached the driver or plant between the kill and the operator's acknowledgement (F6-06). The interlock stays TRIPPED. |
| **Closure** | The operator ack writes `end outcome=QUARANTINED`, and the chain verifies (F6-07). After the syringe is removed and the interlock is reset, the next order is released normally (F6-08). |
| **Also added** | The controller now accepts a new order only with the arm at HOME and the syringe empty, so a quarantined syringe cannot be reused. |
| **Limits** | (1) The journal records software intent and observations; reconciliation trusts the simulated plant's report of the physical state. (2) The chain is tamper-evident, not tamper-proof. (3) Journal `fsync` runs inside the 20 ms control loop: 3 overruns in 877 ticks were observed after a restart. Moving the writes out of the loop is Phase F work. (4) Power loss and torn writes are tested on the host (torn tail detected); power-cut tests on the target have not been run. |

## Defects found by these tests and fixed (2026-11-29)

1. **Latched acknowledgement.** An operator ack sent while nothing was held was stored and silently cleared the *next* safety stop: F8 went straight from SAFE_STOP to QUARANTINE. Acks are now refused unless the controller is in a holding state, and any pending ack is cleared on every transition (test F-ACK).
2. **"Stopped" was treated as "done".** When the interlock stopped the plunger, the controller saw the arm idle and advanced to WEIGH. A plunger step now completes only if the syringe reached its target volume; otherwise SAFE_STOP "plunger stopped short".
3. **No permit revocation on a controller safety state.** The interlock now trips (CTRL_STOP) when the controller's heartbeat reports any safety state. It also has its own plunger force limit (FORCE). Host checks: `test_interlock 42/0`.
