# QNX feature evidence matrix

Status values: **VERIFIED** (builds for QNX 8.0, runs on the QEMU target, passing test linked) · **PARTIAL** (some proof, gaps listed) · **NOT STARTED**.
Target for every row: QNX 8.0.0 (SDP `com.qnx.qnx800/8.0.0.00141T202311271501L`), x86_64, QEMU 8.2.2 — Phase B/C first verified under **TCG**, re-verified under **KVM (nested, `-cpu host`)** on 2026-11-29; from Phase D on, results are KVM unless labelled, image from `mkqnximage` (see `phase-b-qnx-boot.md`).

| Feature | QNX API / tool | Source file | Runtime proof | Test ID | Status |
|---|---|---|---|---|---|
| Custom image, scripted | `mkqnximage --type=qemu` | `qnx/image/vm/local/options`, `qnx/image/run-qemu.sh` | `phase-b-qnx-boot.md` | B-boot | PARTIAL — image boots; TrueDraw binaries are deployed by scp, not yet baked into the image |
| Native QNX program | `qcc -Vgcc_ntox86_64`, `ChannelCreate` | `qnx/hello/hello.c` | `phase-b-qnx-boot.md` | B-hello | VERIFIED |
| Message passing + timeouts | `name_attach`, `name_open`, `MsgSend`, `MsgReceive`, `MsgReply`, `MsgError`, `TimerTimeout` | `qnx/plant/plant.c`, `qnx/lib/td_qnx.c`, `shared/ipc/td_ipc.c` | `runs/2026-11-29_phase_c_target_tests.txt` | C-03, C-09…C-14 | VERIFIED |
| Pulses | `_PULSE_CODE_UNBLOCK`, `_PULSE_CODE_DISCONNECT` handling | `qnx/plant/plant.c` | `runs/2026-11-29_phase_c_service_logs.txt` (`ev=unblock`) | C-14, C-15 | PARTIAL — kernel pulses handled; no application pulses sent yet |
| Resource manager `/dev/scale` | `dispatch_create_channel`, `iofunc_*`, `secpol_resmgr_attach` | `qnx/drivers/scale/scale_resmgr.c` | `runs/2026-11-29_phase_c_target_tests.txt` | C-01…C-08, C-15…C-17 | VERIFIED (attached via `secpol_resmgr_attach`; **no policy loaded yet**, so it behaves as `resmgr_attach` — `secpol_perms_set=0`) |
| Resource manager `/dev/arm` | | | | | NOT STARTED |
| Driver-enforced permit | | | | | NOT STARTED |
| Security policy (deny gateway → `/dev/arm`) | `secpolcompile`, `mkqnximage --secpol` | | | F4 | NOT STARTED (tools present in SDP: `secpol`, `secpolcompile`, `secpollaunch`, `secpolgenerate`) |
| `SCHED_FIFO` control loop + high-res timers | | | | | NOT STARTED (note: default `CLOCK_MONOTONIC` resolution on target is 1 ms) |
| `SCHED_SPORADIC` gateway | | | | F9 | NOT STARTED |
| HAM supervision | | | | F6 | NOT STARTED |
| Power-Safe journal | | | | | NOT STARTED |
| Kernel tracing | `tracelogger` (present in SDP) | | | | NOT STARTED |
| Telemetry line | `devctl` on `/dev/scale` → JSON lines | `qnx/tools/td_telemetry.c` | `runs/2026-11-29_phase_c_telemetry.jsonl` | C-telemetry | VERIFIED (format v1; bridge not built) |
