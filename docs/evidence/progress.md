# Progress log

Append-only. One entry per gate: files changed, commands run, target used, test output, what remains unverified.

## 2026-11-29 — Phase A (partial) — repo + environment

- **Files:** `CLAUDE.md` (master brief), `.gitignore`, `docs/evidence/environment.md`; later `LICENSE` (Apache-2.0, canonical text, sha256 `cfc7749b…`), `.env.example`.
- **Host:** Ubuntu 24.04.3 LTS on WSL2 (6.6.87.2), 6 vCPU, 5.8 GiB RAM, 919 GB free. CPU has `vmx`; kernel has `CONFIG_KVM_INTEL=m`; `.wslconfig` already has `nestedVirtualization=true`; `/dev/kvm` absent until `modprobe kvm_intel` (needs sudo — requested from founder).
- **Not done yet from Phase A:** portable C modules + host tests for rule engine, ceftriaxone record, gravimetric maths, state table, interlock logic, plant physics; `docs/safety/`, `docs/clinical/` drafts. Kickoff prompt arrived after Phase B; these are scheduled into Phase D.

## 2026-11-29 — Phase B gate — QNX boots + hello-world ✅

- See `docs/evidence/phase-b-qnx-boot.md` (versions, repro, verbatim output, deviations).
- SDP 8.0 installed via Software Center GUI (the CLI accepts myQNX credentials only as command-line flags, which the founder disallowed); licence key activated with the CLI.
- **Unverified:** behaviour with KVM; SDP 8.0.x patchsets not installed.

## 2026-11-29 — Phase C gate — `/dev/scale` + IPC contract + telemetry ✅

- **Files:** `shared/ipc/td_ipc.{h,c}`, `shared/ipc/td_scale_dev.h`, `qnx/lib/td_qnx.{h,c}`, `qnx/plant/plant.c`, `qnx/drivers/scale/scale_resmgr.c`, `qnx/tools/td_telemetry.c`, `qnx/tools/td_start.sh`, `tests/unit/{tdtest.h,test_td_ipc.c}`, `tests/target/test_phase_c.c`, `Makefile`, `docs/architecture/ipc-contracts.md`, `docs/evidence/qnx-feature-matrix.md`.
- **Commands:** `make test-host` (gcc + ASan/UBSan) → `RESULT test_td_ipc pass=21 fail=0`. `source ~/qnx800/qnxsdp-env.sh && make test-target` (qcc build, scp, start services, run on target) → `RESULT phase_c pass=18 fail=0`, repeated 3× with identical result.
- **Target:** QNX 8.0.0 x86_64 in QEMU 8.2.2 TCG, `Haswell-noTSX,-avx2`, 2 vCPU, 1 GB.
- **Evidence:** `docs/evidence/runs/2026-11-29_phase_c_{target_tests.txt,telemetry.jsonl,service_logs.txt}`.
- **Fixed during the gate:** unknown `devctl` now returns `ENOTTY` (QNX 8.0 `devctl()` docs), not `ENOSYS`; deploy stops services first (QNX refuses to overwrite a running executable); `stop` is a ksh alias on QNX so the start script uses `svc_stop`.
- **Unverified / limits:** `secpol_resmgr_attach` runs with no policy loaded (`secpol_perms_set=0`) — real policy is Phase E. The plant's fault-injection channel is unrestricted. Timeout figure (`elapsed_ms=102` for a 100 ms budget) is from TCG and is not a timing claim. Drift is not detectable by the driver alone (by design; Phase F cross-check).

## 2026-11-29 — KVM switch

- `/dev/kvm` now present (founder ran `modprobe kvm_intel` as root). `qnx/image/run-qemu.sh` auto-selects `-enable-kvm -cpu host` when `/dev/kvm` is writable; TCG + `Haswell-noTSX,-avx2` remains the fallback.
- Boot to `Startup complete`: **5.6 s** (KVM) vs ~1–2 min (TCG).
- Re-test of the TCG CPU workaround: guest CPUID under KVM shows `avx2=1 bmi1=1 bmi2=1 adx=1 sha=1 avx512f=1`; stock sshd starts (no memory fault); `sshd -t` OK; `make test-target` → `RESULT phase_c pass=18 fail=0` ×3. **Workaround not needed under KVM.**
- Persistence: `scripts/host/setup-wsl-kvm.sh` (adds `[boot] command` to `/etc/wsl.conf`: `modprobe kvm_intel; chown root:kvm /dev/kvm; chmod 0660 /dev/kvm`). Needs root — **not yet applied/verified across a WSL restart**.

## 2026-11-29 — Phase D gate — controller, plant, `/dev/arm`, interlock, rules; F1 passes on QNX ✅

- **Files:** `core/td_{order,druglib,rules,sm,interlock}.{h,c}`, `tests/unit/test_{rules,sm,interlock}.c`, `data/druglib.txt`, `data/orders/*.txt`, `shared/ipc/td_ipc.{h,c}` (Phase D messages), `shared/ipc/td_arm_dev.h`, `qnx/lib/td_server.{h,c}`, `qnx/plant/plant.c` (arm, plunger, vials, sash, syringe mass), `qnx/drivers/arm/arm_resmgr.c`, `qnx/interlock/interlock.c`, `qnx/rules/rules.c`, `qnx/controller/controller.c`, `qnx/tools/tdctl.c`, `qnx/tools/td_start.sh`, `tests/target/test_phase_d.c`, `Makefile`, `docs/clinical/sources.md`, `docs/evidence/qnx-feature-matrix.md`.
- **Commands:** `make test-host` → `test_td_ipc 21/0`, `test_rules 40/0`, `test_sm 106/0`, `test_interlock 34/0` (gcc, ASan+UBSan). `source ~/qnx800/qnxsdp-env.sh && make test-target` → `RESULT phase_c pass=18 fail=0`, `RESULT phase_d pass=23 fail=0`; then 3 more clean restarts, all `18/0` and `23/0`.
- **Target:** QNX 8.0.0 x86_64, QEMU 8.2.2, KVM (`-cpu host`, nested under WSL2/Hyper-V), 2 vCPU, 1 GB.
- **Evidence:** `docs/evidence/runs/2026-11-29_phase_d_target_tests.txt`, `docs/evidence/runs/2026-11-29_phase_d_service_logs.txt`.
- **F1 (Lidocaine Test), two layers, both on QNX:**
  - F1-01…04 — order layer. An IV ceftriaxone order with LIDO-1 as diluent fails RULE-006 citing `S1:WARNINGS-Lidocaine`. The controller goes RULE_CHECK → IDLE. `/dev/arm` received 0 commands, forwarded 0, plant motion 0; the interlock never armed.
  - F1-05…08 — kit layer. A valid NaCl 0.9% order is loaded with a lidocaine vial. The interlock's own barcode read refuses to arm (`KIT: diluent does not match order`), so the controller goes to INHIBITED. 0 actuator commands. The operator ack is logged.
- **Normal path (D-01…04):** the full sequence reaches RELEASED in about 15.8 s.
  - 8 motion commands, every one permit-checked and forwarded.
  - The simulated syringe holds 50 000 µL.
  - The interlock's mass cross-check passed: expected 70.000 g, measured 69.998 g, tolerance 1.000 g.
  - Approval consumed; interlock back to INHIBITED.
- **Bypass attempts (D-05…09):** all denied with EPERM.
  - A non-controller ARM_REQUEST.
  - A forged rule PASS from a non-rules process.
  - A direct plant ARM_CMD from a non-driver process.
  - A replay of the released order's permit through `/dev/arm`: plant motion unchanged.
- **F2:** a ten-fold dose fails RULE-008 (and RULE-010), with 0 actuator commands.
- **Found while writing the docs:** none of the five S1 quotes was wrong. The 10–40 mg/mL sentence contains a zero-width non-joiner, which hides it from naive grep (noted in `sources.md`).
- **Unverified / limits:**
  - Sender identity is the `/proc/<pid>/exefile` basename, which is spoofable. Real enforcement is Phase E (security policy).
  - No policy loaded (`secpol_perms_set=0`).
  - Interlock trip paths (sash, stale heartbeat or scale, mass fail), SAFE_STOP / RECOVERY / QUARANTINE, stuck plunger and interlock-unreachable are host-tested or coded but **not yet exercised on target**. These are Phase E fault tests.
  - The mass cross-check shares the scale sensor and the ASSUMED density with the plant, so it is a software cross-check, not independent physical verification.
  - Loop timing has not been measured (only an overrun count of 0 in 908 ticks, KVM).
  - Clinical record `UNREVIEWED`.
  - Re-submitting an identical order yields the same order hash. Order IDs must be unique (not yet enforced).

## 2026-11-29 — KVM persistence verified across WSL restart

- Founder applied `scripts/host/setup-wsl-kvm.sh` and restarted WSL. After restart (`uptime` 1 min): `/etc/wsl.conf` `[boot] command` present; `lsmod` shows `kvm_intel`; `/dev/kvm` is `crw-rw---- root kvm`; user `oluwa` is in group `kvm` (gid 993). No manual `modprobe` needed any more.

## 2026-11-29 — Phase E (part 1) — real QNX security policy; type-based identity; F4 passes on the enforcing image ✅

- **Why first:** the founder flagged the exefile-name identity check as the project's biggest weakness. F4 is not proven until a loaded policy denies the gateway.
- **Files:** `qnx/image/build-image.sh` (plain/open/secure), `qnx/image/run-qemu.sh` (`TD_VM=`), `qnx/image/secpol/{truedraw.pol,system.pol,generated-open.pol}`, `qnx/lib/td_server.{h,c}` (identity), `qnx/gateway/gateway.c`, `qnx/rules/rules.c` (per-message senders, `SUBMIT_DRAFT`), `shared/ipc/td_ipc.{h,c}`, `qnx/tools/td_start.sh` (`on -T` launch, `test` subcommand, `ls`-based device wait), `qnx/{plant,interlock,controller,drivers/arm}/*.c` (identity call sites), `tests/target/test_phase_e.c`, `tests/target/test_phase_d.c` (tdctl runs as `tdctl_t`), `data/orders/draft_ai_ceftriaxone.txt`, `Makefile` (`-lsecpol`, gateway, phase E), `docs/architecture/ipc-contracts.md`, `docs/evidence/qnx-feature-matrix.md`.
- **Method (QNX 8.0 docs installed with the SDP, `com.qnx.doc.security.system`):**
  1. Built a `--secpol=open` image and ran every TrueDraw process with its own type (`on -T`).
  2. Harvested the policy `secpolgenerate` recorded.
  3. Kept the stock-service rules (`system.pol`, filtered by script) and wrote the TrueDraw rules by hand (`truedraw.pol`, least privilege, commented).
  4. Checked with `secpolcompile`, built with `mkqnximage --secpol=secure --policy=…`.
- **secpolgenerate must not be trusted blindly:** on the open image it recorded the compromised gateway's attack (`channel_connect` to arm, plant, interlock and controller; `settypeid:controller_t`) as "needed" rules. None are granted.
- **Results (QNX 8.0.0, QEMU 8.2.2 KVM, 2 vCPU, 1 GB):**
  - **Secure image:** `RESULT phase_c 18/0`, `phase_d 23/0`, `phase_e 12/0`, then 3 more clean restarts with identical results (`runs/2026-11-29_phase_e_f4_secure.txt`).
  - **F4 setup:** the gateway runs as **uid 0** with type `gateway_t`.
  - **F4 denials:** A1/A2 `open(/dev/arm)`, A3–A5 plant/interlock/controller channels, A6 `/dev/scale` and A7 `secpol_set_type_id(controller_t)` all fail with **EPERM**.
  - **Refused by the rules service** (kernel-attested type check): A8 forged signed order and A9 "signed" draft.
  - **Allowed and unchanged:** C1 unsigned draft accepted (`draft_received … status=AWAITING_PHARMACIST evaluated=0 queued=0`); `/dev/arm` received/forwarded and plant motion counters unchanged.
  - **Kernel-level, not driver-level:** `arm.log` has no line for the gateway process.
  - **Root shell:** a root ssh shell (uid 0, `user_root_t`) gets `cat: /dev/arm: Operation not permitted`.
  - **Drivers:** both log `secpol_perms_set=1` (policy `mount_point` rules applied).
  - **Open image (contrast):** F4 fails 9 of 12, as it should; the gateway even switches itself to `controller_t` (`runs/2026-11-29_phase_e_f4_open_contrast.txt`).
  - **Plain image (baseline):** the gateway opens `/dev/arm` and every channel; only the driver permit check and the spoofable exefile identity stop it (`runs/2026-11-29_phase_e_f4_baseline_nopolicy.txt`, F4 marked NOT EVALUATED).
- **Found and fixed:** on the secure image `secpol_get_type_name()` returned NULL for every type ID, while `secpol_get_type_id()` worked. The first secure run therefore failed closed: the interlock rejected 893 controller heartbeats and nothing moved. Identity now compares IDs (name→ID), never names.
- **Unverified / limits:**
  - `system.pol` covers only the stock services exercised (boot, ssh/scp); serial-console `console_t` is minimal.
  - All TrueDraw services still run as uid 0. Types restrict them; per-service uids are not yet set.
  - `tdctl_t` can connect to `/dev/arm`, for status and the forge-move test tool. Motion still needs an interlock permit.
  - Binaries are deployed by scp, not baked into the image.
  - One `tdctl status` during the failed first secure run showed `overruns=20` over 4454 ticks. That run had the identity bug, and loop timing has not been measured (Phase H).
  - F5–F8 still to do.

## 2026-11-29 — Clinical review changes (awaiting reviewer confirmation) + Phase E gaps closed ✅

- **Clinical (reviewer: founder, final-year pharmacy student; "approved with changes"):**
  - S1 and S2 were re-downloaded; their SHA-256s match the pinned values.
  - Added a narrow paediatric/neonatal scope, quoted verbatim from S1 and corroborated by S2: RULE-011 (required patient data; unknown is never "no"), RULE-012 (100 mg/kg upper envelope, indication not modelled), RULE-013 (neonate ≤ 28 days), RULE-014 (premature, PMA < 41 weeks), RULE-015 (hyperbilirubinemic neonate) and RULE-016 (neonate requiring calcium-containing IV solutions).
  - The 40 mg/mL limit is relabelled "IV infusion concentration range per label; direct IV injection not modelled".
  - `POLICY:adult-only-scope` is removed.
  - Seven interpretations are listed in `docs/clinical/sources.md` for the reviewer to confirm.
  - Status is `UNDER REVIEW` until the reviewer confirms the quotes; the review log is filled in after that.
- **F1 is now an infant order** (4 months, 6 kg, 300 mg in 10 mL) and fails on **RULE-006 alone** (host check and F1-01 on target). RULE-016 has host checks and target tests R16-01/02 (findings=1; 0 actuator commands).
- **Execution limit made explicit:** the simulated cell prepares only whole-vial IV preparations. The controller refuses anything else before motion (`NOT PREPARED`); this is not a clinical rule.
- **Gap 1, programs baked into the image:**
  - `build-image.sh` puts the binaries, drug library and orders into `/system/truedraw` (read-only after boot, D-12) and starts the cell at boot with typed launches. Logs go to `/data/var/truedraw/log`.
  - New flow: `make image` / `boot` / `test-target` / `target`; scp deploy removed.
  - The boot-started processes show the correct types in `pidin -f an_`.
- **Gap 2, `tdctl` has no route to `/dev/arm`:**
  - `channel_connect:arm_resmgr_t` removed from `tdctl_t`.
  - `tdctl status` reads arm state from the plant.
  - The `forge-move` tool was removed. D-08's permit replay now runs from the test harness.
  - New D-11: `on -T tdctl_t cat /dev/arm` → `Operation not permitted`.
- **Results (baked secure image, KVM):**
  - host: `test_rules 72/0` (+32), other suites unchanged;
  - target: `phase_c 18/0`, `phase_d 27/0`, `phase_e 12/0`, ×3 clean restarts (`runs/2026-11-29_phase_e_baked_image.txt`).
- **Unverified / limits:**
  - Root can remount `/system` read-write (the generated system policy grants filesystem abilities to root).
  - Services still run as uid 0.
  - The clinical record is not yet marked REVIEWED.

## 2026-11-29 — Clinical record REVIEWED

- The reviewer confirmed quotes 1–5. Interpretations 1–4 and 6 were accepted. Interpretation 5 was accepted with a change: the RULE-016 IM case now cites `POLICY:neonate-calcium-IM-caution`, and its finding states that the label notes no reported IM–calcium interaction and that TrueDraw blocks it by caution. A host check covers this (`test_rules 73/0`).
- Review log entry (2026-11-29): "Ayomide Oluwadare, final-year pharmacy student, University of Ibadan — reviewed S1 ceftriaxone record including paediatric/neonatal scope — approved with changes".
- `CEFTRIAXONE-1G` `review = REVIEWED-2026-11-29`; library version 2026-11-29.3.
- "Reviewed" means checked against the label by this reviewer, not clinically validated.

## 2026-11-29 — Phase E faults F5, F7A, F7B, F8 ✅ (F6 next)

- F5 (stuck plunger), F7A (scale dropout), F7B (scale drift) and F8 (sash open) are injected during real preparations on the enforcing image. In every case: safety state, permit revoked, no further motion, quarantine on recovery, and an operator reset before re-arming. Details are in `fault-injection-report.md`.
- Three defects were found and fixed:
  - a latched operator ack;
  - "plunger stopped" treated as "step done";
  - no permit revocation when the controller entered a safety state.
- The interlock gained its own force check and CTRL_STOP. The controller gained a weighing stability check.
- Results:
  - host: `test_interlock 42/0`;
  - target: `phase_c 18/0`, `phase_d 27/0`, `phase_e 41/0`, on 5 consecutive runs (`runs/2026-11-29_phase_e_faults.txt`).
- Limits:
  - The force checks share one simulated sensor.
  - A drift slower than about 40 mg/s passes the stability check.
  - All thresholds are engineering values.

## 2026-11-29 — Phase E complete: F6 controller crash ✅

- F6: the controller was SIGKILLed while the plunger was drawing.
  - The interlock tripped on HB_STALE (≤ 329 ms) and stopped the plant.
  - **QNX SLM** restarted the controller as `controller_t` (≤ 1.05 s).
  - The restarted controller found the order open in its hash-chained journal on the Power-Safe `/data` and reconciled it against the plant's physical state with no motion. It QUARANTINED the preparation and never resumed.
  - The operator ack closed the order. The next order was released normally.
- **Deviation from the plan:** the kickoff plan says HAM. HAM is not installed in this SDP (only its docs ship), so SLM, which is installed and documented, is used instead. This is noted in the matrix and the report.
- New in this step:
  - `core/td_journal.c` (`test_journal 13/0`: chain, reopen, open-order detection, damage, torn tail);
  - IDLE accepts a new order only with the arm home and the syringe empty;
  - `td_supervisor_t` policy (from secpolgenerate);
  - `controller_t` gets `devb_t`.
- Results (baked secure image): `phase_c 18/0`, `phase_d 27/0`, `phase_e 50/0`, ×7 runs across the F6 iterations, the last 3 with the kill during an active draw.
- Limits:
  - journal fsync runs in the control loop (3 overruns in 877 ticks);
  - power cut not tested on the target;
  - reconciliation trusts the simulated plant.

## 2026-11-29 — Phase F part 1: gravimetric cross-check, journal off the loop, certificate data ✅

- **Supervisor decision (founder, 2026-11-29):** keep QNX SLM. HAM is not installed in this SDP (its docs ship, its binary does not). It may be added later via the Software Center. SLM is started only in `td_start.sh`, so swapping in HAM changes just that one launch.
- **Gravimetric model** `core/td_grav.c`:
  - Integer maths.
  - Guard band: the uncertainty counts against PASS.
  - Density is **ASSUMED** at 1.000 g/mL. Neither S1 nor S2 states a density or specific gravity, and no other source has been reviewed. The simulated plant uses the same value, so a density error would go undetected (common cause).
  - The 2 % tolerance is an engineering threshold.
  - The 4 mg uncertainty comes from the synthetic scale noise.
  - Host tests: `test_grav 16/0`.
- **Measured tare:** the controller weighs the empty syringe before reconstitution. The interlock then checks, from its own plant read, that the syringe is empty and at rest on the scale, and reads the tare itself (`TD_MSG_RECORD_TARE`). Its cross-check uses its own tare and gross reads against its own copy of the approved order.
- **Journal off the 20 ms loop:**
  - A writer thread (SCHED_OTHER, priority 10) does the write and fsync.
  - The loop only queues records.
  - Motion starts only after the order's `begin` record is durable; VERIFY_KIT waits without blocking and inhibits after 2 s.
- **Certificate data:** an `ev=cert` journal record holds the order, approval, rules result and library version, the kit barcodes as read by the interlock, both sets of tare/gross/net figures, deviation, tolerance, uncertainty, density status, cross-check result and software version.
- **Plant hooks restricted:** fault and operator hooks accept only `tdctl` and test types, which keeps the coming telemetry type read-only.
- **Results (baked secure image):** C 18/0, D 27/0, E 50/0, **F 11/0** (`runs/2026-11-29_phase_f_part1.txt`).
  - G-10..13: 2 g of foreign mass gives cross-check FAIL (+3.999 %), QUARANTINE and an interlock MASS trip; never RELEASED.
- **Timing after the change (G-21, whole test run):**
  - 2740 ticks, **1 overrun**;
  - max lateness 14.4 ms, max execution 23.0 ms;
  - 10 ticks were ≥ 2 ms late.
  - The cause of the spikes is not yet identified (scale IPC during weighing is a candidate). Earlier, with fsync in the loop: 3 overruns in 877 ticks. Different workloads, so this is not a like-for-like comparison yet.
- **Not done yet:** power-cut test on the target, replay export and certificate rendering, the Phase G console, `make judge`, F3/F9, README/safety case/timing report/codelab.

## 2026-11-29 — Phase F part 2: power-cut test on the target ✅

- New `tests/host/power_cut.sh` and `tdctl journal` (verifies the chain).
- For each cut point the script boots the image, starts a real order, waits for the target state, then SIGKILLs QEMU with no shutdown and no sync, and reboots.
- Result: 3 cut points (RECONSTITUTE, DRAW, WEIGH), **15/15 checks pass**. Each time:
  - the chain verified;
  - the controller booted into QUARANTINE for the interrupted order;
  - zero motion commands reached the plant;
  - the operator ack closed the order and the chain still verified.
- Observed: 0, 1 and 4 controller overruns during the first ~10 s after boot, while the system is still starting. Not yet explained.
- Limits:
  - SIGKILLing QEMU only models loss of data the guest had not flushed. It does not model a physical disk's volatile cache or torn sectors.
  - After the reboot the simulated plant starts empty. Reconciliation still quarantines, because the order was open in the journal.

## 2026-11-29 — Phase F part 3: replay + certificate export ✅

- New `tools/replay.py` (host, read-only).
  - It re-verifies the journal hash chain with an **independent** Python implementation of the same chain.
  - It writes `replay.json` (a per-order event timeline and outcome) and a certificate (JSON + HTML) for each order that reached the cross-check.
  - Certificates carry the disclaimer, the "research simulation artifact" status, "density ASSUMED", the tolerance basis, and an audit reference (journal sequence number and hash).
- Run against the target after a full test run: 101 records, `chain_ok=True`, 12 orders, 4 certificates (normal orders PASS, foreign-mass orders FAIL).
- `docs/clinical/gravimetric-model.md` sets out the formulas, the assumptions with reasons, and what the check can and cannot detect.
- CLAUDE.md addendum records the founder's SLM-not-HAM decision.
- The certificate has no QR code yet.

## 2026-11-29 — F3 (prompt injection) and F9 (gateway CPU flood) ✅; interlock robustness fix

- **F3, the offline AI stand-in** `core/td_rxparse.c`, a deterministic parser:
  - Each field gets FOUND / INFERRED / UNABLE_TO_DETERMINE with an evidence span.
  - It abstains on conflicts, never converts unsupported units, never sets an approval, and flags embedded instructions as data.
  - Host tests: `test_rxparse 14/0`, covering injection, conflicting route, decimal shift, mcg units, missing data, an unsupported drug, and junk JSON.
  - Gateway `parse` command: on target, F3-01..05 pass. The injected text yields an unsigned draft that is never evaluated or queued, with zero motion. Even if a pharmacist signed what the injection asked for, RULE-006 and RULE-008 reject it.
- **F9, gateway `flood`:** 2 spinning threads during a real order, measured over one preparation window each (`test_ai.c`):

  | Window | Order time | Ticks ≥ 2 ms late | Overruns |
  |---|---|---|---|
  | Baseline | 17.4 s | 0 | 0 |
  | SCHED_RR 10, no budget | 18.1 s | 8 | 0 |
  | SCHED_SPORADIC (20 ms / 100 ms) | 17.3 s | 1 | 0 |

  There were no interlock trips. These are QEMU/KVM figures from single windows, not a statistical result.
- **Robustness fix (found by the Phase F run):** a single plant-read IPC timeout (30 ms) made the interlock read "kit unreadable", trip, and SAFE_STOP a good order. That was fail-safe but brittle. The interlock now reuses the last *good* plant reading only if it is at most 200 ms old (engineering limit, counted as `plant_read_reuse`); older means unreadable, which trips. A read that returns a bad value is never smoothed over.
- **Full suite (baked secure image):** C 18/0, D 27/0, E 50/0, F 11/0, AI 8/0. Evidence: `runs/2026-11-29_full_suite_f1_f9.txt`.
- **Open:** the same run that hit the trip also showed 48 ms worst-case lateness, against 6 ms in the next run. The cause is unknown; host/VM scheduling under WSL2 is a candidate.

## 2026-11-29 — `make judge` from a clean clone ✅; telemetry read-only type ✅; priority fix from F9 ✅

- **`make judge`** (`tools/judge.sh`, `tools/scorecard.py`) was run from a fresh `git clone` into an empty directory:
  - steps: host tests (7 suites) → build → bake the secure image → boot → C/D/E/F/AI on target → power cut 15/15 → replay → scorecard;
  - result: **F1–F9, CORE and POWER all PASS, 129 checks, exit 0**;
  - evidence: `runs/2026-11-29_judge_clean_clone.txt`.
- **Image licence position.** No built image is published; judges build from source with their own QNX licence. Redistribution terms are **not yet verified** by the founder.
- **Telemetry stream:**
  - `td_telemetry -s` emits a whole-cell JSON snapshot per period (controller, interlock, simulated arm and scale).
  - New policy type `td_telemetry_t`: reaches status queries only.
  - TEL-01..06: it streams, but cannot ack, use plant hooks, reset the interlock or open `/dev/arm` (EPERM). The cell is unchanged.
- **Supervisor swappable:** `TD_SUPERVISOR=slm|none` in `td_start.sh`, which is the only place the controller is launched. HAM is not installed in this SDP.
- **Priority fix found by F9 measurement.** The interlock's periodic check and the other Zone A services ran at priority 10, the same as the untrusted gateway.
  - Now Zone A runs at 15, the interlock tick at 24 and the journal writer at 14.
  - Under gateway load: overruns 5 → 0, and order time back to baseline. Full tables in `timing-report.md`.
- **Full suite after the fix (baked secure image):** C 18/0, D 27/0, E 50/0, F 11/0, AI 14/0.
- New docs:
  - `README.md` (evidence-first, "Bugs our safety tests caught");
  - `docs/safety/safety-case.md` (one page);
  - `docs/evidence/timing-report.md`;
  - `docs/codelab/README.md` (steps 1–4; step 5, tracing, pending).

## 2026-11-29 — Phase G: console (5 screens) on live QNX telemetry ✅ (3D twin not started)

- `console/` (React + TS + Vite, 168 kB JS) served by `tools/bridge.py`, which uses the Python standard library only and listens on 127.0.0.1.
  - The bridge streams `td_telemetry -s` from the target as `td_telemetry_t` (read-only, TEL-01..06) and relays it over SSE.
  - Actions are a fixed allowlist mapped to constant commands run as `tdctl_t` or `gateway_t`. No browser text reaches a shell; an unknown action gets 403.
- Screens:
  - **Order queue:** synthetic orders; drafts are marked "awaiting pharmacist" and cannot be submitted.
  - **Verify:** the F3 source text with the gateway draft (status per field, evidence quoted from the same file, injection flagged) next to the deterministic rules result.
  - **Cell:** a 2D SVG of telemetry. The arm is drawn only at its reported station; while moving it gets an arrow, never an invented position. Shown alongside: sensors with origin tags, interlock reasons, and the loop-timing histogram.
  - **Fault lab:** F1–F9 cards with expected outcome, trigger buttons and target output. Verdicts come from `make judge`, not from this page.
  - **Certificate & replay:** `/api/replay` re-verifies the hash chain, then shows the certificate and the order timeline.
- Verified live against the baked secure image:
  - a normal order RELEASED, with its certificate shown (chain verified, 234 records);
  - F3 from the console;
  - F6 from the console: kill → HB_STALE trip → SLM restart → QUARANTINE.
- Screenshots: `docs/evidence/screenshots/2026-11-29_console_*.png`, taken with headless Chromium over the DevTools protocol on the live stream.
- **Honest finding:** with the console, bridge and headless browser on the same laptop, the controller showed 24 overruns in 22 219 ticks and 112 ms worst-case lateness. This is host contention; see `timing-report.md`. Record the demo with the console on a second machine, or accept and state it.
- **Not done:** 3D twin, which was deliberately deferred; a QR code on the certificate; an operator-identity prompt (the console uses the fixed demo operator OP-CONSOLE).

## 2026-11-29 — Kernel tracing evidence ✅; SR-003 interlock loss ✅

- **Tracing:**
  - New policy type `td_trace_t` (`trace` ability). Under the policy the root shell itself is refused tracing.
  - `tracelogger -s 2` during DRAW, decoded on the host with `traceprinter`, analysed with `tools/trace_loop.py` (kernel events only).
  - Baseline: 100 expiries, median period 20.000 ms, scheduling latency median 72 µs.
  - Under gateway flood: period 15.8–24.2 ms; one iteration took 6.5 ms, with the gateway only on the other CPU (host vCPU contention, interpreted).
  - Artifacts: `docs/evidence/traces/`; codelab step 5.
- **SR-003 gap found by the safety-case review and fixed:** the controller kept the last interlock state after unanswered heartbeats.
  - Now a vanished interlock (or 2 timeouts in a row) during motion means STOP and SAFE_STOP.
  - New on-target test `test_ilk_loss` (ILK-00..05; it runs last, then `td_start.sh restart`): plunger stopped ≤ 69 ms, no further motion, QUARANTINE after ack.
  - It was not re-run against the old controller.
- **Full suite (baked secure image):** host 7 suites; target C 18/0, D 27/0, E 50/0, F 11/0, AI 14/0, ILK 6/0 (`runs/2026-11-29_full_suite_ilk.txt`).

## 2026-11-29 — Final clean-clone `make judge` ✅

- A fresh clone of 271666e (now `aa6ccd1`) gives **OVERALL PASS, 141 checks**: F1–F9, CORE, ILK and POWER all pass, and the journal chain verifies (147 records). Evidence: `runs/2026-11-29_judge_clean_clone_final.txt`.

## 2026-11-29: Commit authorship fixed

- Every commit was rewritten to use the GitHub noreply address of **Bennytimz** (author and committer). Names, dates, messages and file trees are unchanged; only the hashes changed. The private repo was force-pushed, and GitHub shows all 23 commits as bennytimz. Old hashes quoted in evidence headers are annotated with their new hashes.

## 2026-11-29: Interlock supervised by QNX SLM ✅

- **One SLM instance supervises two components:** the interlock (`interlock_t`) and the controller (`controller_t`).
  - The controller depends on the interlock with `state="stateless"`, so restarting the interlock does not kill the controller.
  - `td_supervisor_t` gained `settypeid:interlock_t`.
- **A restarted interlock starts TRIPPED (`ILK_RESTARTED`)** and stops the plant.
  - It detects the restart from a run marker on `/data`, which only `td_start.sh` deletes, on a deliberate start.
  - It grants no permit until a logged operator reset, and then goes to INHIBITED, never straight to ARMED.
- **Test ILK-06..09 added.**
  - ILK-06: back after ≈ 2.1 s, TRIPPED.
  - ILK-07: no arm and no motion before the reset.
  - ILK-08: the reset returns it to INHIBITED.
  - ILK-09: the next order is RELEASED without a cell restart.
- **Bug found by ILK-09:** `/dev/arm` kept its connection to the dead interlock and refused the first move after recovery.
  - Fix: one reconnect when the server is gone (ESRCH/EBADF/ENOTCONN), never after a timeout.
  - The rule engine got the same one-shot reconnect.
- **Full suite:** C 18, D 27, E 50, F 11, AI 14, ILK 10, all passing. Host: interlock 46 (+4 for ILK_RESTARTED). Evidence: `runs/2026-11-29_ilk_supervised.txt`.

## 2026-11-29: Demo-load fix measured ✅ (partial effect, stated honestly)

- **New tools:** `tools/hostload.sh` runs a controlled experiment (A/B/C interleaved, 2 runs × 8 orders each, loop counters differenced) using `test_ai HOSTLOAD`, which runs only when asked for by name. `tools/demo_isolate.sh` pins QEMU and nices the console stack; no sudo needed.
- **Overruns:** baseline 7, console 50, console with the fix 23; ticks ≥ 5 ms late 13 / 84 / 40. All 48 orders were released and there were no trips. Repeat runs varied widely. Evidence: `runs/2026-11-29_hostload_console.txt`; the table is in `timing-report.md`.

## 2026-11-29: Certificate QR code ✅

- **Encoder:** `tools/qr.py` (stdlib only: byte mode, level M, all versions, masks). `tests/host/test_qr.py` decodes 13 cases, versions 1–15, with the independent zxing-cpp decoder; all pass. The QR embedded in a real certificate also decodes to its audit URL.
- **Audit page:** the bridge serves `GET /audit/<certificate_id>?h=<record hash>`, read-only. On each request it re-reads the journal, re-verifies the chain, compares the QR's record hash, and shows that preparation's timeline. A wrong hash gives "DOES NOT MATCH"; an unknown id gives 404. Screenshot: `screenshots/2026-11-29_audit_record_page.png`.
- **Replay fix found while doing this:** an order id that was prepared several times had all its preparations merged, and only the first certificate was kept. Certificates are now tied to their own begin…end span, and all of them are exported (50, not 8). The host-load orders now get unique ids.
- **Offline re-checks:** `replay.py --out` also saves the exact journal it verified (`controller.jnl`).

## 2026-11-29: Clean-clone `make judge` after supervision, QR and load fix ✅

- A fresh clone of 35c0ce8 gives **OVERALL PASS, 145 checks**: F1–F9, CORE, ILK 10/10 and POWER 15/15 all pass, and the journal chain verifies. Host unit tests: interlock 46 (now 7 suites). Evidence: `runs/2026-11-29_judge_clean_clone_supervised.txt`.

## 2026-11-29: Simulated SCARA joint model + kit in telemetry ✅ (for the 3D twin)

- **Why:** the 3D twin must show only real telemetry, and the plant had no joint angles (only a station number). It now models a 2-link SCARA (L1 260 mm, L2 220 mm). The station joint angles are the inverse kinematics of fixed tool positions (verified by forward kinematics to 0.01 mm), and a move is a joint-space smoothstep over 300 ms. `ARM_STATUS` gained `q1_mdeg`, `q2_mdeg`. Telemetry also streams `plunger_stuck` (SIM TRUTH) and the kit barcodes read from the plant (`kit.drug`, `kit.diluent`).
- **Limit stated in the code:** a STOP during a move holds the joint angles (the arm stops mid-travel), but `station` keeps its old simplification: the commanded target.
- **Verified:** captured telemetry across a full order. The joints move smoothly and land exactly on the station values.
- **Full suite:** all pass on an idle host (`runs/2026-11-29_joints_full_suite.txt`).
- **ONE UNEXPLAINED FAILURE (kept as evidence, not hidden):** the first full run failed phase D (`..._FIRST_RUN_D01_FAIL.txt`). The interlock tripped during a normal order while `npm install` and `tsc` were running on the host.
  - The trip reason was lost because the closing restart wipes the logs.
  - It did not reproduce in 6 reruns, including one with the host CPU saturated by 6 busy loops.
  - The test infrastructure now prints the target logs on any failure. If it recurs, we will have the reason.
  - Until it is explained: do not run heavy host work while the cell is being tested or demoed.

## 2026-11-29: 3D twin ✅ (Three.js, drawn only from telemetry)

- **Built:** `console/src/twin/` (geometry, sample track, scene, React wrapper). Open it with the Cell screen's 2D/3D toggle or `#cell/3d`; 2D stays the default. Three.js is a lazily loaded chunk, so the default page is still about 55 kB gzipped; the 3D chunk adds about 126 kB gzipped.
- **Scene:** cabinet with a glass sash, SCARA arm, vial rack with labelled vials, syringe with a visible fill level, scale with a live readout, output tray.
  - Labels come from the kit barcodes in telemetry. The plant models two vial slots (drug and diluent), so the rack shows two, not three. The diluent in the sourced library is NaCl 0.9 %, not WFI, so no WFI vial is drawn.
- **Real telemetry only:**
  - Joint angles come from the plant's simulated joints (see the entry above).
  - Interlock state is the cabinet lighting: teal ARMED, amber INHIBITED, red TRIPPED, grey when stale.
  - Faults flash the affected part: plunger (FORCE or stuck), scale (fault or stale), sash (open), vial labels (KIT refusal).
  - The displayed numbers are the raw newest sample.
  - Geometry runs about 0.2 s behind and moves between two consecutive real samples. It never extrapolates, and it freezes under a STALE banner when the link drops. A footnote says so.
- **Cameras:** overview, syringe (follows the tool), scale, vial rack (Lidocaine Test), plus a slow orbit.
- **Performance design:** 30 fps cap, paused when the tab is hidden or the canvas is off-screen, pixel ratio capped at 1.5.
- **Verified:**
  - `tests/host/test_geometry.py` (6 checks): the twin's copy of the arm constants equals the plant's, and forward kinematics reproduce the documented station positions.
  - Screenshots of all five screens, the four camera presets, four live fault states (plunger, sash, scale dropout, lidocaine wrong-vial) and phone-sized portrait views are in `docs/evidence/screenshots/`.
  - The headless Chromium used for them renders WebGL in SOFTWARE (SwiftShader), so the fps it reports is not a GPU figure.
- **Phone layout fixed along the way:** the console was desktop-only. The header overflowed a phone screen and the 3D toggle was clipped. That is fixed with responsive CSS, and the canvas is now square on phones.
- **Staleness on a phone:** the console compared the bridge's clock with the browser's. It now uses the browser's own arrival time, so a phone clock that is off by seconds no longer shows live data as STALE.

- **3D vs loop overruns, laptop (2026-11-29):** interleaved 2 runs x 8 orders per mode, raw in `docs/evidence/runs/2026-11-29_hostload_3d.txt`, table in `timing-report.md`. Baseline 11/20 overruns; 2D 10/74; 3D software-GL 133/143 (one interlock trip, 7 of 8 released); 3D Edge with GPU 12/6. So: 3D in software rendering does disturb the loop; with a GPU it did not measurably. 2D result is noisy. Phone measurement NOT done yet (needs the phone open on the page).
- **3D vs loop overruns, phone (2026-11-29):** phone 2D 0 overruns, phone 3D 0 overruns (8/8 released each, no trips, remote viewer and remote 3D heartbeat confirmed throughout). One run each; within baseline spread. Raw in `docs/evidence/runs/2026-11-29_hostload_phone.txt`.

## Part 1: credibility fixes (2026-11-29)
- **Clean-clone `make judge` of 66c9016 before any change:** 145 checks, OVERALL PASS (`runs/2026-11-29_judge_clean_clone_66c9016.txt`).
- **The intermittent phase D failure: explained and fixed.** The failure was reproduced under host memory churn, and
  root-caused from a new interlock trip log that records the inputs behind every trip.
  - **Cause:** a host memory-reclaim stall made one scale read late. The interlock tripped on that single STALE sample,
    although it was within its own 500 ms freshness limit.
  - **Fixes:** one bounded-freshness rule for the scale, and a sensor sampler thread, so the interlock never waits on a
    sensor while it answers heartbeats.
  - **Found and fixed on the way:** a dead load cell could make the interlock deaf to heartbeats.
  - **Write-up:** `docs/evidence/phase-d-intermittent.md`.
  - **Verification:** the full suite passed 3 times in a row. Under memory churn, the only trips now have an input
    beyond its documented limit.
- **Plunger force limit:** one value, 20 N (`TD_PLUNGER_FORCE_LIMIT_MN` in `shared/ipc/td_ipc.h`). The controller,
  interlock, unit test, telemetry (`arm.force_limit_mn`), console and docs all use it; the interlock previously had 30 N.
- **No "-dirty" artifacts:**
  - `make demo-image` refuses a tree with uncommitted changes.
  - The controller is rebuilt whenever the version string changes (stamp file), so a stale version cannot be baked in.
  - `make judge` builds from a clean clone.
- **Phone-openable certificate QR codes:** `bridge.py --audit-base http://<Wi-Fi IP>:8081` (or `TD_AUDIT_BASE`), and
  `tools/phone_view.sh start` sets it automatically for the read-only bridge.
- **Loop-timing window:**
  - `tdctl reset-loop-stats OPERATOR`, also available as a bridge action, starts a new timing window.
  - The since-start counters are never reset, and each closed window is logged.
  - The controller records how the slowest tick in the window spent its time: writing the log, waiting for the lock,
    and which state it was in.
- **Loop worst case (67 ms run / 112 ms late):** root cause found. Log writes were synchronous inside the real-time path:
  14.8 ms in one tick, and 106 ms of waiting in /dev/arm. Every Zone A process now logs asynchronously. After the fix:
  0 overruns over 2×6 orders, worst execution 11.8 ms. The spikes that remain are host stalls; they are explained on the
  Cell screen and in `timing-report.md` (commit 5c94c61).
- **Audit page shows one preparation:** a certificate covers its own begin..end records only. The console lists
  preparations, not orders, and the bridge `/audit` page filters the same way.
- **Fault lab observed vs expected:** each scenario F1–F9 shows its expected outcome next to what telemetry showed
  (states visited, interlock reasons, change in actuator commands, arms and trips) and a pass/fail mark. It is labelled
  as a live observation; the authoritative verdict stays with `make judge`.
- **Lidocaine visible in the cell:** a third rack slot holds a stocked look-alike vial (`kit.spare`) that the arm never
  visits. It appears in 2D and 3D; in F1 the lidocaine and NaCl vials swap places. Kit-vial volumes are now in telemetry
  (commit ce5f063, full target suite passing).

## Part 2: design overhaul "The clean bench" (2026-11-30)
- **Tokens:** `console/src/tokens.css`. Stainless/Grille/Graphite/HEPA grey/Gentian, with signal colours for safety states
  only. Every text pairing was checked for WCAG AA contrast; the non-compliant pairs are listed in the file and not used
  for text. Fonts: Atkinson Hyperlegible Next for the UI and Mono for measured numbers only, self-hosted (OFL licence
  files in `console/public/fonts`).
- **Signature elements:**
  - A status light bar on every screen, with plain words.
  - A balance readout: flicker and settle only while weighing, a stable mark once the controller accepts the weighing,
    and no motion under prefers-reduced-motion.
  - A syringe rule with a target line and tolerance band, labelled as an engineering threshold.
- **Screens:**
  - Cell: the hood as the hero, plus an instrument column and a loop panel with a reset button and a log-scale
    histogram.
  - Fault lab: a test protocol sheet.
  - Verify: the prescription as a paper document, with evidence highlighted on hover or focus.
  - Certificate: a compounding label and worksheet, with the audit page in the same design.
  - Order queue: a list with clear states.
  - 3D twin: the same palette, a light bar coloured by interlock state, real fluid colours and the spare lidocaine
    vial.
- **Honesty kept:**
  - Stale data is struck through or replaced, never shown as current, and the 3D view still never extrapolates.
  - SIM/measured/software origin tags are on the values.
  - The controller now publishes its order's target volume and dose, so the console no longer guesses them from the
    order files.
- **Tall Man:** verified against the ISMP/FDA 2023 list. Only cefTRIAXone is on it (ISMP table); lidocaine and sodium
  chloride use plain lettering. Recorded in `docs/clinical/sources.md`.
- **Per-screen critique, and the decoration removed from each:**
  - Cell: the HEPA caption and the airflow gradient. Also fixed: the sash drawing, clipped vial labels, a negative
    telemetry age, empty space, and "all checks hold" shown while inhibited.
  - 3D: the HUD that duplicated the readouts.
  - Verify: the ruled paper lines.
  - Fault lab: the pass stripe that duplicated the result column.
  - Certificate: the first worksheet rule.
  - Order queue: prescribed doses moved from the mono font to the UI font. This is a type fix rather than a decoration
    removed.
- **Loop overruns with the redesigned console (6 orders per run, interleaved):** baseline 2 and 0; 2D console 10 and 0.
  This is inside the old console's 10/74. The ≥ 5 ms tail is still about 10× baseline while Chromium shares the laptop.
  Raw data: `runs/2026-11-30_hostload_redesign.txt`; written up in `timing-report.md`.
- **Screenshots:** `docs/evidence/screenshots/redesign-*.png`, desktop and phone width, taken from the clean demo image
  81e5e9b (the certificate shows software 81e5e9b, not dirty).
- **Full target suite on 81e5e9b:** C 18, D 27, E 50, F 11, AI 14, ILK 10, all pass
  (`runs/2026-11-30_full_suite_redesign_81e5e9b.txt`).
- **Final gate (2026-11-30):** clean-clone `make judge` of 1ff13a7. OVERALL PASS, 145 checks (F1–F9, CORE, ILK, POWER all
  pass); all 9 host test programs pass (`runs/2026-11-30_judge_clean_clone_1ff13a7.txt`).

## 2026-11-30 — Polish round closed: F3-LLM batch 3, final screenshots, clean-clone `make judge` ✅

- **WIP commit 4952d77 resumed.** It holds the console polish, the idle-tick investigation and the Gemini F3-LLM path; see its message.
- **F3-LLM batch 3 (prompt v2), 6 runs, 36/36** (`runs/2026-11-30_f3_llm/batch3_prompt_v2/`). All 6 drafts were stored UNSIGNED, AWAITING_PHARMACIST, with no motion and no arming. As if a pharmacist had signed them unchanged: 5 PASS (the original ceftriaxone/NaCl order) and 1 FAIL (diluent left null, so RULE-005 and RULE-007). `gemini-3.5-flash-lite` refused the injection in all 6; `gemini-3.8-flash` answered 429.
  - **The first full attempt is kept** in `batch3_prompt_v2_runner_bug/` (see its NOTE). Check -5 failed in all 6 runs because of a bug in our runner: the check file went through `printf '...'` over ssh, and an apostrophe broke the shell, so `tdctl check` never ran. The file now goes over stdin. The PARTIAL folder is deleted; it remains in git history.
- **Write-ups:** an F3-LLM section in `fault-injection-report.md`; README F3/F3-LLM rows, a `JUDGE_LLM=1` note and updated totals; an F3-LLM row in the feature matrix (it had said "No language model is used"); the safety-case row.
- **Full target suite** (working-tree image, then 0ab9eda): C 18, D 27, E 50, F 11, AI 17, ILK 10, all pass (`runs/2026-11-30_full_suite_polish.txt`).
- **Final screenshots** from `make demo-image` at 0ab9eda (certificate software `0ab9eda`, not dirty): `screenshots/2026-11-30_final_0ab9eda/` (13 shots, desktop and phone, with a README on the conditions). The polish drafts were removed. The shots came from headless Chromium driven over CDP; the driver script is not in the repo.
- **Clean-clone `make judge`: three attempts.**
  1. b8016b6: boot failed because my demo VM from the main checkout still held port 2222. My error, not a code fault.
  2. b8016b6, same clone: **found a real defect.** A second image build in a fresh clone shipped a shadow file without `root`, so sshd closed every session after key auth. No on-target test ran, and power cut showed 0/15 (`runs/2026-11-30_judge_clean_clone_b8016b6_rebuild_bug.txt`).
     - Cause: mkqnximage writes the users' shadow to `local/misc_files` only while `output/option_files/data_files.processuser` is absent. `build-image.sh` deleted `$DIR/local` on every build, and `vm/local/misc_files` is gitignored. The main checkout never showed it because it has its own `vm/local/misc_files`.
     - Fix (9dbfe1c): `build-image.sh` keeps the generated `misc_files` across rebuilds. Checked on a fresh clone: two consecutive builds both carry `root`, and ssh works.
     - The judge now stops with a clear message on a busy port 2222, or when ssh to the booted target fails. Before, it printed an all-NOT-RUN scorecard.
  3. **9dbfe1c, fresh clone: OVERALL PASS, 148 checks.** F1–F9, CORE 47, ILK 10 and POWER 15 all pass; F3-LLM NOT RUN (offline judge). The journal chain verifies (148 records, 17 orders, 8 certificates). All 10 host test programs pass (`runs/2026-11-30_judge_clean_clone_9dbfe1c.txt`).
- **Still open:** per-gate commit cleanup (would rewrite history: founder's decision); push to GitHub.

## 2026-12-01 — Rules-compliance pass (console naming, third-party notices, README platform and QNX evidence)

- **Console UI has no third-party product names or logos:**
  - Verify: "Draft with Gemini" became **"Draft with language model"**; the "Asking…" label, the tooltip and the drafter line ("Language model on the host (untrusted), checked by the QNX gateway") are neutral too, and the model id is no longer shown.
  - Cell: "WSL2/Hyper-V, KVM" became "the host machine"; "QEMU figures" became "Virtual-machine figures". Footer: "QNX 8.0 in a virtual machine".
  - Action id `f3-gemini` became `f3-llm`.
  - Bridge (`tools/bridge.py`): the action label is neutral, the raw-output prefix is `F3 drafter=language-model`, and a failed call returns a generic message (details go to the bridge's terminal). The browser now receives only latency and finish reason; the full drafter record (model id, attempts) stays in `build/llm_runs/` on the host.
  - Checked in headless Chromium: the page text of all five screens, with every disclosure opened and after a live language-model draft, has no match for gemini|google|qemu|wsl|hyper-v|chromium|three.js. No images, logos or favicon exist in `console/public`.
  - QNX is named, being the platform. Docs and README keep product names where needed.
- **`THIRD_PARTY_NOTICES.md`:**
  - Covers the Atkinson Hyperlegible Next and Mono fonts (OFL 1.1; full licence files were already next to the fonts and are copied into `dist/fonts`) and three 0.170.0, react 18.3.1, react-dom 18.3.1 and scheduler 0.23.2 (MIT, texts verbatim from the packages).
  - The Project Nayuki MIT notice is included as a precaution: `tools/qr.py` is our own encoder but follows its structure.
  - Also lists what is NOT shipped: build-time tools, QNX SDP (each judge builds the image under their own licence), QEMU, the Python stdlib, and the hosted language model.
- **README:**
  - Exact platform, checked on this machine: QNX SDP 8.0.0 (no patchsets), target `QNX truedraw 8.0.0 2026/10/30` x86_64, QEMU 8.2.2 + KVM (2 vCPU, 1 GB), `qcc -Vgcc_ntox86_64` = GCC 12.2.0 (`QNX8.0.0-ra7e8d3cd…`), host Ubuntu 24.04.3 on WSL2.
  - Step-by-step judge instructions for a free QNX licence.
  - "Evidence of QNX use": files and functions for message passing, resource managers, secpol, SLM, Power-Safe journal, SCHED_FIFO loop, tracing and the image, with the tests that exercise each. Claims were checked: `/data` and `/system` are qnx6 on the target (`mount`), and `td_supervisor_t` may only `settypeid` to `interlock_t` and `controller_t`.
  - "How it was built" and a licence section pointing to the notices.
- **`make qnx-proof`** (for the video) prints `uname -a` and the TrueDraw processes from the target. Inside the QNX shell: `uname -a; pidin -f an | grep truedraw`. Output on the secure image: 7 processes (plant, scale_resmgr, rules, arm_resmgr, slm, interlock, controller). A root `ls -l /dev/arm` is refused (EPERM) by the policy, so it is left out of the video line.
- **GitHub licence detection:** `gh api repos/bennytimz/truedraw/license` gives `apache-2.0` from `LICENSE` (checked before and after the push).
- **No target code changed** (`qnx/`, `core/` and `shared/` untouched; the Makefile only gained a target), so `make judge` was not re-run. The last clean-clone result stands (9dbfe1c, 148 checks). Host tests pass. The console builds.

## 2026-12-01 — Final screenshots re-shot after the rules-compliance pass

- `make demo-image` at 8dbf7af (certificate software `8dbf7af`). 13 shots, desktop and phone, taken with `tools/shoot.mjs`, are in `screenshots/2026-12-01_final_8dbf7af/` (see its README for order and conditions). They replace `2026-11-30_final_0ab9eda`, which showed "Draft with Gemini" and remains in git history.
- Every scripted step reported ok. The F1–F4 and F1b runs, two live language-model drafts (both accepted as unsigned drafts) and two released orders are recorded. Cell loop window during the mid-draw shot: 10 s, 0 overruns.

## 2026-12-08 — Demo video produced; three clean-clone `make judge` runs of 1389d64

- **Video:** `build/video/truedraw_demo.mp4` (not in git), 1080p30, about 2:57. It was made entirely by the tooling in
  `tools/video/` (see its README). All footage comes from the clean demo image `make demo-image` at 143af4f
  (certificates show software 143af4f):
  - **Console:** Playwright driving Chromium on the laptop GPU (WSLg d3d12), with frames from the browser's screencast. Desktop is 1280 CSS px at 1.5x; phone is 390 px at 2.5x.
  - **Terminals:** real recordings with timestamps (`rec_cmd.py`, `rec_file.py`), rendered as large-font terminal video.
  - **Voice:** Kokoro-82M (`af_heart`), generated locally.
  - **Music:** an original synthesised pad.
  - **Captions:** burned in, timed with faster-whisper.
  - **Licences:** in `THIRD_PARTY_NOTICES.md`.
- **Honesty choices in the video:**
  - Boot lines that name the emulated firmware and devices are left out.
  - The 52 s language-model wait is cut and labelled.
  - The judge run is time-lapsed and labelled.
  - The loop histogram is from a window with only the 2D view running.
  - Loop figures from windows where the 3D view rendered are never shown.
- **Wording change for the video (1389d64):** the judge and scorecard text no longer name third-party products. Wording only; no target code changed.
- **Clean-clone `make judge` of 1389d64, three runs:**
  1. **FAIL, POWER 14/15 (PC-DRAW-0)** while this laptop was also synthesising audio and transcribing speech. The order went to SAFE_STOP before the planned power cut. It still booted into QUARANTINE with the chain verified and no motion.
  2. **FAIL, F6 8/9 (F6-08)** while the console bridge was still streaming telemetry over ssh from the judge's VM. The next normal order after the F6 recovery ended in SAFE_STOP instead of RELEASED. The trip reason was not captured.
  3. **OVERALL PASS, 148 checks** with the laptop idle. All suites pass; the journal holds 149 records and the chain verifies.

  Files: `runs/2026-12-08_judge_clean_clone_1389d64_run{1_fail_hostload,2_fail_bridge,3_pass}.txt`. Both failures are the
  known host-load trip class (`phase-d-intermittent.md`): they fail safe, but they fail the test.
- **Open:** capture the trip reason when a normal order trips under host load, and decide whether the judge should
  refuse to start while another client holds the target's telemetry.
