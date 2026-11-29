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
