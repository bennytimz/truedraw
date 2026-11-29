# Clinical sources and record provenance

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

**Review status of every clinical record: `UNREVIEWED`** — awaiting review by the founder (final-year pharmacy student) and, ideally, a qualified pharmacist/lecturer. Nothing in `data/druglib.txt` may be described as "reviewed" until this file records who reviewed it and when.

## Rules for this library

1. Every numeric or categorical clinical value in `data/druglib.txt` carries a reference: `@S<n>:<anchor>` (a source below), `@POLICY:<anchor>` (a TrueDraw scope decision, not a clinical fact) or `@SYNTHETIC` (allowed only in products marked `synthetic = yes`). The loader (`core/td_druglib.c`) rejects any value without one.
2. Values are copied from the source text, not from memory. Each anchor below quotes the exact sentence it relies on.
3. Sources are pinned by document version and the SHA-256 of the exact file retrieved, so a reviewer can verify the same text.

## S1 — Ceftriaxone for Injection, USP (Civica) — US prescribing information (SPL)

| Field | Value |
|---|---|
| Publisher | U.S. National Library of Medicine, DailyMed (manufacturer label) |
| Set ID | `96f3fc1e-84f4-4e9b-91ac-19a1692f227a` |
| SPL version | 6, effective 2026-09-14 |
| Retrieved | 2026-11-29 via `https://dailymed.nlm.nih.gov/dailymed/services/v2/spls/96f3fc1e-84f4-4e9b-91ac-19a1692f227a.xml` |
| Human-readable page | https://dailymed.nlm.nih.gov/dailymed/drugInfo.cfm?setid=96f3fc1e-84f4-4e9b-91ac-19a1692f227a |
| SHA-256 of retrieved XML | `2880281e17c73443bd82b40dcf0d4736804dab781cf96dd2f7c85de5ea77df31` |

Note: this is a US label. Nigerian (NAFDAC-registered) product labelling may differ; a reviewer should confirm against the product actually used.

| Anchor used in `druglib.txt` | Library value | Verbatim source text (section) |
|---|---|---|
| `S1:WARNINGS-Lidocaine` | `iv.forbidden` includes `LIDO-1` | "Intravenous administration of ceftriaxone solutions containing lidocaine is contraindicated." |
| `S1:Interaction-with-Calcium` | `iv.forbidden` includes `RINGER`, `HARTMANN` | "Do not use diluents containing calcium, such as Ringer's solution or Hartmann's solution, to reconstitute ceftriaxone vials or to further dilute a reconstituted vial for IV administration because a precipitate can form." |
| `S1:DOSAGE-ADULTS-total-daily-dose` | `max_daily_dose_mg = 4000` (adults) | "The usual adult daily dose is 1 to 2 grams given once a day (or in equally divided doses twice a day) depending on the type and severity of infection. … The total daily dose should not exceed 4 grams." |
| `S1:COMPATIBILITY-IV-10-to-40-mg-per-mL` | `iv.max_conc_mg_per_ml = 40` | "Concentrations between 10 mg/mL and 40 mg/mL are recommended; however, lower concentrations may be used if desired." (DOSAGE AND ADMINISTRATION). The source XML contains a zero-width non-joiner inside "mg/mL"; search on "Concentrations between 10". **Interpretation to review:** TrueDraw treats 40 mg/mL as an upper limit (above it = FAIL) and does not enforce the 10 mg/mL lower figure, because the label permits lower concentrations. |
| `S1:DIRECTIONS-IV-1gm-9.6mL` | `iv.recon_volume_ul = 9600` | IV reconstitution table: "1 gm 9.6 mL"; "After reconstitution, each 1 mL of solution contains approximately 100 mg equivalent of ceftriaxone. Withdraw entire contents and dilute to the desired concentration with the appropriate IV diluent." |
| `S1:DIRECTIONS-IM-1gm-3.6mL-250mg-per-mL` | `im.recon_volume_ul = 3600` | IM reconstitution table (columns 250 mg/mL, 350 mg/mL): "1 gm 3.6 mL 2.1 mL". |
| `S1:COMPATIBILITY-IV-stability-table` | `iv.diluents = SWFI, NACL-0.9, DEX-5, DEX-10` | The IV stability table lists Sterile Water, 0.9% Sodium Chloride, 5% Dextrose and 10% Dextrose, among others. TrueDraw lists only these four; the absence of a diluent here means "not in the demo library", not "incompatible". |
| `S1:COMPATIBILITY-IM-stability-table` | `im.diluents` includes `LIDO-1` | The IM stability table lists "1% Lidocaine Solution (without epinephrine)". This is why lidocaine is valid for IM and forbidden for IV, which is the F1 contrast. |
| `S1:HOW-SUPPLIED-1gm-vial` | `strength_mg = 1000` | HOW SUPPLIED: "Vials containing ceftriaxone sodium equivalent to 1 gm ceftriaxone". |
| `S1:DOSAGE-AND-ADMINISTRATION` | `routes = IV, IM` | "Ceftriaxone may be administered intravenously or intramuscularly." |

## S2 — Ceftriaxone for Injection, Pharmacy Bulk Package (Hospira) — corroborating source

| Field | Value |
|---|---|
| Set ID | `36c07ebf-b091-483e-b2c4-f0fc0c2b4186` |
| SPL version | 5, effective 2026-11-12 |
| Retrieved | 2026-11-29, DailyMed v2 SPL XML |
| SHA-256 | `58dc7558ca45d5877389b3a85735d1a34ca14ab00e23246c69118662daaea1a6` |

This label contains the same lidocaine contraindication, calcium warning, adult maximum of 4 grams and 10–40 mg/mL sentence. It is used only as corroboration; no library value cites S2 alone.

## POLICY anchors (TrueDraw scope decisions, not clinical facts)

| Anchor | Meaning |
|---|---|
| `POLICY:adult-only-scope` | The demo library covers adults only. Paediatric and neonatal rules (including the neonatal calcium contraindication) are deliberately **not** modelled; non-adult orders are rejected. |
| `POLICY:pharmacist-gate` | An order must carry a demo pharmacist identity (`PHARM-` prefix) to pass RULE-001. It is a demo identity, not authentication. |

## Engineering values that are NOT clinical (in QNX code, labelled at the point of use)

| Value | Where | Status |
|---|---|---|
| Fluid density 1.000 g/mL | `qnx/interlock/interlock.c` (expected mass), `qnx/plant/plant.c` (simulated truth) | **ASSUMED** — not sourced. The plant and interlock share this assumption (common cause); a sourced density for the reconstituted solution is Phase F work. |
| Syringe tare 20.000 g | as above | **SYNTHETIC** |
| Mass tolerance 2% of fluid mass | `interlock -t` (ppm) | **ENGINEERING DEMO THRESHOLD**, not a clinical acceptance criterion |
| Plunger force limit 20 N | `qnx/controller/controller.c` | **ENGINEERING THRESHOLD** for the simulated stuck-plunger fault |

## Review log

| Date | Reviewer | Scope | Outcome |
|---|---|---|---|
| — | — | — | Not yet reviewed |
