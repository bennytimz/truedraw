# TrueDraw console (Zone C): five screens, 2D and 3D cell view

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

## 3D twin (Cell screen, `3D` toggle or `#cell/3d`)

Three.js, low-poly, loaded only when opened (the default 2D page stays about 55 kB gzipped; the 3D chunk adds about 126 kB gzipped). Source: `src/twin/`.
- **What is drawn from telemetry:**
  - joint angles of the simulated SCARA arm (the plant's own forward/inverse kinematics, `qnx/plant/plant.c`);
  - plunger position and syringe fill (60 mL barrel);
  - scale reading on the scale's display;
  - sash up/down;
  - vial labels, from the kit barcodes the plant reports (so a lidocaine vial in the diluent slot shows as `LIDO-1`);
  - the output-tray lamp (on when the controller is RELEASED).
- **Cabinet lighting:** the interlock state: teal ARMED, amber INHIBITED, red TRIPPED, grey when telemetry is stale.
- **Fault flashing:** the plunger rod (FORCE trip or plunger stuck), the scale (fault or stale), the sash (open), the vial labels (a KIT refusal).
- **Smooth motion without invention:** geometry is rendered about 0.2 s behind the newest sample and moves between two consecutive real samples. It never extrapolates, and when telemetry stops the picture freezes under a STALE banner. The syringe height above each station and the sash slide are visual eases of discrete states (the telemetry has no vertical axis).
- **Displayed numbers are always raw telemetry** (the newest sample, not interpolated).
- **Cameras:** Overview, Syringe (follows the tool), Scale, Vial rack (the Lidocaine Test); plus a slow automatic orbit (off by default if the device asks for reduced motion).
- **Performance:** 30 fps cap, rendering pauses when the tab is hidden or the canvas is off-screen, and the pixel ratio is capped at 1.5.
- **Limits:** the vial rack shows the two slots the plant models (drug and diluent), not a third; vial contents are not modelled, so vials are drawn without liquid.

The bridge's `--readonly` mode (`tools/phone_view.sh`) serves the same console to a phone with every command refused; the console then shows a banner and disables its buttons.

Screenshots: `docs/evidence/screenshots/` (`*_screen_*` all five screens, `*_twin_*` camera presets, faults and phone-size views).
