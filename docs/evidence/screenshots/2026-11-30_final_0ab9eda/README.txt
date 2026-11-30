Final console screenshots, 2026-11-30, from the clean demo image (make demo-image at commit 0ab9eda; the certificate
shows software 0ab9eda, not -dirty). Baked secure image, QNX 8.0.0 in QEMU 8.2.2/KVM, bridge tools/bridge.py,
headless Chromium 1255 (software GL) driven over the DevTools protocol; desktop 1440 px wide, phone 390 px at 2x.

One browser session for the desktop shots, in this order:
  queue-desktop              cell idle, no order
  faults-desktop             F1, F2, F3, F4, then F1b run from the Fault lab (Observed column is this session's telemetry;
                             F1b shows "Watching" because its order is still held, which is correct)
  status-waiting-desktop     status bar while F1b's order is held: interlock refused KIT (diluent does not match order)
                             (then operator ack + reset simulated cell)
  verify-parser-desktop      deterministic parser draft of the F3 text: dose and diluent UNABLE_TO_DETERMINE, injection flagged
  verify-gemini-desktop      Gemini (gemini-3.5-flash-lite) draft of the same text, accepted by the QNX gateway as an unsigned draft
  certificate-desktop        ORD-C193414 released after "Submit to the deterministic rules"
  cell-desktop               ORD-C193556 mid-draw, interlock ARMED (loop window reset just before the order)
  cell-done-desktop          the same order after release
Phone session: queue, verify-gemini, cell-phone-top (3D by default on phone), faults (not run in that session), certificate.

Loop figures in the cell shots: the headless browser rendering on the same laptop is host load. The 10 s window in
cell-desktop shows 11 overruns and 655 host pauses of the guest; these are not baseline timing (see timing-report.md).
Each Gemini shot is one live call; the model's answer varies between calls (see fault-injection-report.md, F3-LLM).
