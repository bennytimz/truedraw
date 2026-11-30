# TrueDraw safety case: one page

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

**Claim.** In the simulated cell, an untrusted, AI-assisted workflow cannot make an unsafe preparation move, and any fault the cell detects stops motion and quarantines the preparation rather than releasing it.
**Scope.** Software running on QNX 8.0 (QEMU/KVM target); a simulated robot, scale and vials; one reviewed clinical record (S1 ceftriaxone, reviewed by the founder, a final-year pharmacy student, 2026-11-29). This is an engineering argument for judges and is not certification evidence.

## Argument structure

1. **Motion is default-deny, and the denial sits below the controller.** `/dev/arm` (a resource manager) asks the **separate** interlock process for a permit on every motion command, within a 20 ms timeout. A missing reply, a timeout or a replayed permit means no motion. The interlock arms only after its **own** checks: a rule-engine PASS for this exact order hash, a kit barcode match read from the plant, the sash closed, fresh scale data, and a controller heartbeat.
2. **Untrusted code has no route to the actuator, and the kernel enforces that.** Under the enforcing QNX security policy, the AI gateway (`gateway_t`) can connect only to the rule engine's draft inbox. Drafts are never evaluated, queued or armed, and only a pharmacist-signed order is evaluated.
3. **Clinical rules are deterministic, sourced and run before motion.** Each rule cites a label section or a POLICY anchor (`docs/clinical/sources.md`). A FAIL means the order never reaches the interlock.
4. **Detected faults stop motion and quarantine.** No automatic resume, no automatic re-arm: recovery needs an operator acknowledgement, then reconciliation (journal versus physical state), then QUARANTINE if anything is uncertain, then an explicit reset.
5. **The record cannot be silently rewritten.** The journal is append-only and hash-chained on Power-Safe `/data`. Motion starts only after the order's `begin` record is durable. Replay independently re-verifies the chain.

## Hazards → requirements → evidence (all on the baked, enforcing image unless noted)

| Hazard | Requirement | Mechanism | Test IDs | Status |
|---|---|---|---|---|
| Wrong diluent (lidocaine IV) | SR-008 identity/route mismatch blocks workflow | RULE-006, plus the interlock's own barcode check | F1-01..08 | PASS |
| Ten-fold dose | SR-001 no motion before an approved, validated order | dose-limit rule; interlock arms only on PASS | F2-01..02 | PASS |
| Neonate + calcium IV | SR-001 | RULE-016 (label) | R16-01..02 | PASS |
| AI draft is wrong or injected | SR-001, SR-002 | offline parser abstains; a language model's answer must pass a strict schema on QNX; draft inbox only; rules still apply | F3-01..08, F3L-* (optional, online), host `test_rxparse`, `test_llmdraft` | PASS |
| Compromised gateway drives the arm | SR-002 AI gateway cannot reach actuators | QNX security policy (`channel_connect`, `allow_attach`); EPERM at open/connect | F4-00..10, D-11 | PASS |
| Forged permit, PASS or command | SR-004 forged, stale or replayed messages rejected | kernel-attested `type_id` sender check; one-shot permits | D-05..09, C-09..14 | PASS |
| Stuck plunger / occlusion | SR-009 abnormal motion → safe stop | controller step check + interlock FORCE trip | F5-00..06 | PASS |
| Scale dropout during motion | SR-009 | driver STALE flag + interlock freshness (SCALE_STALE) | F7A-00..06, C-15..17 | PASS |
| Scale drift | SR-007 | weighing stability window → QUARANTINE | F7B-00..06 | PASS (limit: drift < ~40 mg/s passes) |
| Sash opens during motion | SR-009 | interlock reads the sash itself (SASH_OPEN) | F8-00..06 | PASS |
| Interlock (safety authority) dies mid-draw | SR-003 loss of safety-monitor communication → inhibit | controller stops the plant on the first unanswered heartbeat (STOP needs no permit); `/dev/arm` refuses every later motion (no permit reply) | ILK-00..05 | PASS (plunger stopped ≤ 69 ms) |
| Interlock comes back after dying | SR-003; re-arming needs a deliberate, logged reset | QNX SLM restarts it as `interlock_t`; the new instance finds the dead one's run marker and starts **TRIPPED (ILK_RESTARTED)**; no permit until an operator reset; then INHIBITED, never ARMED directly | ILK-06..09 | PASS (back ≈ 2.1 s; no motion before reset; next order RELEASED with no cell restart) |
| Controller crashes mid-draw | SR-003 (mirror: loss of the controller) → inhibit; SR-006 no auto-resume | interlock HB_STALE trip; SLM restart; journal reconciliation → QUARANTINE | F6-00..08 | PASS |
| Power cut mid-preparation | SR-006 | durable `begin`; boot-time reconciliation → QUARANTINE | PC-* (15/15, `tests/host/power_cut.sh`) | PASS |
| Delivered volume wrong | SR-007 mass mismatch → hold/quarantine | interlock's own tare and gross → `td_grav` with guard band | G-01..05, G-10..13 | PASS (density ASSUMED) |
| Latched operator action clears a later stop | SR-010 release requires all gates | ack only accepted in a hold state; cleared on every transition | F-ACK | PASS |
| Release without all gates | SR-010 | single state-machine table; RELEASED reachable only via INDEPENDENT_CHECK PASS | D-01, D-10, G-01, host `test_sm` (106) | PASS |
| Untrusted CPU load starves control | (timing, measured only) | SCHED_FIFO 20 loop; gateway budget (SCHED_SPORADIC) | F9-00..02 | MEASURED: safe and completed under load; see `docs/evidence/timing-report.md` |
| Trip without a reason | SR-005 every trip logged with reason code + time | `ev=trip reasons=…` in the interlock log; reason checked in F5–F8 | F5-03, F7A-03, F7B-03, F8-03, F6-02 | PASS |

## Known gaps and common-cause limits (stated, not hidden)

- **Supervisor single point:** one SLM instance supervises both the interlock and the controller. If SLM itself dies, neither is restarted (the cell then fails stopped, as before). SLM gives up after 10 restarts per minute.
- **Restart detection relies on a marker file** on `/data`. If the marker cannot be written, the interlock logs `marker_failed`, and a later restart would come up INHIBITED instead of TRIPPED. It would still have no approvals or permits, so it could not arm without a fresh rule PASS.
- **Shared sensors:** the controller and interlock read the same simulated load cell, plunger force and plant, so their independence is in the software, not in the sensing. The gravimetric check is an *independent software cross-check*.
- **Density is ASSUMED** (1.000 g/mL, no reviewed source), and the plant uses the same value, so the check cannot detect density error (`docs/clinical/gravimetric-model.md`).
- **Thresholds** (2 % tolerance, 20 N force limit (one value for controller and interlock), 200 ms plant-read freshness, stability window) are engineering values, not clinical ones.
- **Reconciliation trusts the simulated plant's report** of physical state. A real cell would need independent sensing.
- **All services run as uid 0.** Isolation is by security type, not by uid. Root can still remount `/system` read-write.
- **Timing** comes from QEMU/KVM on a laptop under WSL2: behaviour in that environment, not hard real-time guarantees.
- **Clinical scope** is one product, reviewed by the founder (a final-year pharmacy student), not clinically validated.
