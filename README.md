# TrueDraw — "Every dose, measured."

Real-time control and safety software for a **simulated** robotic IV-compounding cell, running on **QNX 8.0**.
The robot is simulated; the QNX software is real. Built for the QNX Global Hackathon 2026 (Robotics & Medical).

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

## Evidence (claims → proof)

Only claims with a passing on-target test are listed. Full status, including what is not built yet: [`docs/evidence/qnx-feature-matrix.md`](docs/evidence/qnx-feature-matrix.md).

| Claim | Proof file | Test ID | Video |
|---|---|---|---|
| QNX 8.0 boots in QEMU from our scripted `mkqnximage` image | `docs/evidence/phase-b-qnx-boot.md` | B-boot | — |
| `/dev/scale` is a QNX resource manager; invalid requests are rejected | `docs/evidence/runs/2026-11-29_phase_c_target_tests.txt` | C-01…C-08 | — |
| Versioned IPC contract enforced on target (version, length, type, reserved, timeout) | same | C-09…C-14 | — |
| Sensor dropout is reported as STALE → FAULT, never as a fresh value | same | C-15…C-17 | — |

## Build (work in progress)

```bash
make test-host                                   # portable modules, host unit tests
source ~/qnx800/qnxsdp-env.sh && make qnx        # QNX 8.0 x86_64 binaries
qnx/image/run-qemu.sh && make test-target        # boot target, deploy, run on-target tests
```
`make judge` (one-command reproduction) is planned. Building requires a QNX SDP 8.0 licence (free non-commercial licences are available from QNX).

Licence: Apache-2.0.
