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
