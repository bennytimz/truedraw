# TrueDraw console (Zone C): five screens, 2D cell view

React + TypeScript (Vite). It **displays** QNX telemetry and sends **allowlisted** high-level requests through `tools/bridge.py`. It computes no motion, decides no state transitions and cannot reach `/dev/arm`.

```bash
# Ubuntu host, with the QNX target booted (make boot)
cd console && npm install && npm run build      # once
python3 ../tools/bridge.py                      # http://127.0.0.1:8080/
```

Screens: Order queue · Verify · Cell · Fault lab · Certificate & replay (`#order-queue`, `#verify`, `#cell`, `#fault-lab`, `#certificate-replay`).

Design rules:
- red is used only for faults;
- amber marks holds that need a human;
- one teal accent;
- every number has a unit and monospaced digits;
- telemetry older than 1 s is shown as STALE, never as current;
- origin tags: SIM, SIM TRUTH, SW, MEASURED (SIM).

Screenshots: `docs/evidence/screenshots/`.
