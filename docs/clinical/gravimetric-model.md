# Gravimetric model (independent software cross-check)

Code: `core/td_grav.c` (host tests `tests/unit/test_grav.c`). On the target the **interlock** evaluates it from its **own** `/dev/scale` reads (tare and gross) and its **own** copy of the approved order. The controller computes the same figures from its own reads, and both appear on the certificate. This is an **independent software cross-check**, not independent physical verification: both read the same simulated load cell.

| Quantity | Formula | Unit |
|---|---|---|
| tare | empty syringe at rest on the scale, read by the interlock after it has checked (its own plant read) that the syringe is empty, at the scale and not moving | µg |
| gross | syringe after DRAW, after settling, stable over 500 ms (spread ≤ 20 mg) | µg |
| net | gross − tare | µg |
| expected net | target volume × density | µg |
| estimated volume | net ÷ density | nL |
| deviation | net − expected net; deviation % = 100 × deviation ÷ expected net | µg, % |
| tolerance | expected net × tolerance % | µg |
| verdict | PASS iff \|deviation\| + uncertainty ≤ tolerance (the uncertainty counts against PASS) | — |

## Assumptions and why

| Parameter | Value | Status | Reason |
|---|---|---|---|
| Density | 1.000 g/mL | **ASSUMED** | Neither cited label (S1, S2) states a density or specific gravity for the reconstituted or diluted preparation, and no other source has been reviewed, so no value can be cited. 1.000 g/mL is the nominal value of water, used as a labelled engineering assumption. A real difference between the preparation's true density and 1.000 g/mL appears as a systematic volume error that this check **cannot** detect. The simulated plant uses the same 1.000 g/mL, so in the simulation the check is blind to density error by construction (common cause). The founder's clinical review (2026-11-29) allowed "sourced or justified value, or keep ASSUMED with the reason". |
| Tolerance | 2 % of expected net mass | engineering demonstration threshold | It is not a clinical acceptance criterion. It is configurable (`interlock -t ppm`). |
| Uncertainty | 4 mg | from the SYNTHETIC scale model | Two readings (tare and gross), each ±2 mg simulated noise. |
| Syringe tare | ≈ 20 g | SYNTHETIC | It is measured on every order, not assumed. |

## What it can and cannot detect (from tests)

- **Detects:** foreign mass on the pan after tare (+2 g, i.e. +4 %, gives FAIL and QUARANTINE: G-10..13); gross short-fills; an empty syringe weighed as "gross" (host checks).
- **Detects through other mechanisms:** a drifting or unstable scale is caught by the stability window before the cross-check runs (F7B); a scale dropout is caught by interlock freshness (F7A).
- **Cannot detect:** density error (see above); a slow drift that stays within tolerance; a wrong liquid of similar density (identity is checked by barcodes, F1, not by weight); anything the shared simulated load cell gets wrong for both readers.
