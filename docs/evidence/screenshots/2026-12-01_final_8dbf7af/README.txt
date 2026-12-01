Final console screenshots, 2026-12-01, from the clean demo image: make demo-image at commit 8dbf7af. The certificate
shows software 8dbf7af, not -dirty. This is the console after the rules-compliance pass: no third-party product names
in the UI. These shots replace 2026-11-30_final_0ab9eda (which still showed "Draft with Gemini"); that folder is in git history.
Target: baked secure image (policy enforcing), QNX 8.0.0 x86_64 in QEMU 8.2.2/KVM, 2 vCPU, 1 GB; bridge tools/bridge.py.
Taken with tools/shoot.mjs: headless Chromium 1255 (software GL) over CDP. Desktop is 1440 px wide; phone is 390 px at 2x.
All shots are full page except cell-phone-top.

Desktop session (one browser session, in this order):
  queue-desktop              cell idle, no order
  faults-desktop             F1, F2, F3, F4, then F1b run from the Fault lab. The Observed column is this session's
                             telemetry; F1b shows "Watching" because its order is still held, which is correct.
  status-waiting-desktop     status bar while F1b's order is held: interlock refused KIT (diluent does not match order).
                             Then operator ack and reset of the simulated cell.
  verify-parser-desktop      deterministic parser draft of the F3 text: dose and diluent UNABLE_TO_DETERMINE, injection flagged
  verify-llm-desktop         "Draft with language model": one live call to the hosted model, accepted by the QNX gateway
                             as an unsigned draft (the answer varies between calls; see fault-injection-report.md, F3-LLM)
  certificate-desktop        ORD-C002937 released after "Submit to the deterministic rules"
  cell-desktop               next order (ORD-C003033) mid-draw, interlock ARMED; loop window reset just before the order
  cell-done-desktop          the same order after release
Phone session: queue-phone; verify-llm-phone (a second live call); faults-phone (F1 run in that session);
certificate-phone (certificate first, preparations collapsed); cell-phone-top (3D by default on phone, after a cell reset).

Loop figures: the headless browser renders on the same laptop, which is host load. The 10 s window in cell-desktop shows
0 overruns and 593 host pauses of the guest. These are not baseline timing figures; see timing-report.md.

Reproduce: boot the target (make boot), run the bridge (python3 tools/bridge.py), then drive tools/shoot.mjs; its header
lists every step key. For example:
  FULL=1 node tools/shoot.mjs '{"hash":"#order-queue","w":1440,"h":900,"wait":1000,"out":"queue-desktop.png"}' \
    '{"hash":"#fault-lab","click":["Run",0],"wait":5000,"out":"faults-desktop.png"}'
Steps share one browser session. Before starting a new order, reset the cell ('{"api":["prep-cell"]}'): the controller
refuses a new order while a released syringe is still on the scale. A held order needs "ack" first. The language-model
shot needs a key in .env.local. Run only one VM at a time: a second VM cannot bind port 2222.
