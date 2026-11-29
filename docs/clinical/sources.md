# Clinical sources and record provenance

> TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.

**Review status of the S1 ceftriaxone record: `REVIEWED` (2026-11-29, approved with changes; see the review log).** The reviewer is a final-year pharmacy student, not a registered pharmacist: "reviewed" means checked against the cited label by that reviewer, not clinically validated. `TEST-FLUID-A` is synthetic and not subject to clinical review.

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
| `S1:DIRECTIONS-IV-infusion-10-to-40-mg-per-mL` (was `S1:COMPATIBILITY-IV-10-to-40-mg-per-mL`) | `iv.max_conc_mg_per_ml = 40`. **IV infusion concentration range per label; direct IV injection not modelled.** | DIRECTIONS FOR USE, Intravenous Administration: "Ceftriaxone should be administered intravenously by infusion over a period of 30 minutes, except in neonates where administration over 60 minutes is recommended to reduce the risk of bilirubin encephalopathy. Concentrations between 10 mg/mL and 40 mg/mL are recommended; however, lower concentrations may be used if desired." The source XML contains a zero-width non-joiner inside "mg/mL"; search on "Concentrations between 10". TrueDraw treats 40 mg/mL as an upper limit for IV infusion (above it = FAIL, RULE-010) and does not enforce the 10 mg/mL lower figure, because the label permits lower concentrations (approved by reviewer 2026-11-29, with this relabel). |
| `S1:DIRECTIONS-IV-1gm-9.6mL` | `iv.recon_volume_ul = 9600` | IV reconstitution table: "1 gm 9.6 mL"; "After reconstitution, each 1 mL of solution contains approximately 100 mg equivalent of ceftriaxone. Withdraw entire contents and dilute to the desired concentration with the appropriate IV diluent." |
| `S1:DIRECTIONS-IM-1gm-3.6mL-250mg-per-mL` | `im.recon_volume_ul = 3600` | IM reconstitution table (columns 250 mg/mL, 350 mg/mL): "1 gm 3.6 mL 2.1 mL". |
| `S1:COMPATIBILITY-IV-stability-table` | `iv.diluents = SWFI, NACL-0.9, DEX-5, DEX-10` | The IV stability table lists Sterile Water, 0.9% Sodium Chloride, 5% Dextrose and 10% Dextrose, among others. TrueDraw lists only these four; the absence of a diluent here means "not in the demo library", not "incompatible". |
| `S1:COMPATIBILITY-IM-stability-table` | `im.diluents` includes `LIDO-1` | The IM stability table lists "1% Lidocaine Solution (without epinephrine)". This is why lidocaine is valid for IM and forbidden for IV, which is the F1 contrast. |
| `S1:HOW-SUPPLIED-1gm-vial` | `strength_mg = 1000` | HOW SUPPLIED: "Vials containing ceftriaxone sodium equivalent to 1 gm ceftriaxone". |
| `S1:DOSAGE-AND-ADMINISTRATION` | `routes = IV, IM` | "Ceftriaxone may be administered intravenously or intramuscularly." |

### S1 — paediatric and neonatal scope (added 2026-11-29 at the reviewer's request; quotes 1–5 confirmed by the reviewer 2026-11-29)

Each quote was copied from the S1 XML (SHA-256 above, re-downloaded and re-verified 2026-11-29). Whitespace was normalised; invisible characters in the XML (zero-width non-joiners, non-breaking hyphens) are shown as ordinary text. The S2 column records whether the same sentence appears in S2 (where S2 says "Ceftriaxone for injection" instead of "Ceftriaxone", that is marked as wording only).

| Anchor used in `druglib.txt` | Library value / rule | Verbatim S1 text (section) | In S2? |
|---|---|---|---|
| `S1:PEDIATRIC-USE-established-dosages` | `population` includes `pediatric`, `neonate` | PRECAUTIONS, Pediatric Use: "Safety and effectiveness of ceftriaxone in neonates, infants and pediatric patients have been established for the dosages described in the DOSAGE AND ADMINISTRATION section." | yes, identical |
| `S1:DOSAGE-PEDIATRIC-meningitis-100-mg-per-kg` | `pediatric.max_dose_mg_per_kg = 100` (RULE-012) | DOSAGE AND ADMINISTRATION, PEDIATRIC PATIENTS: "In the treatment of meningitis, it is recommended that the initial therapeutic dose be 100 mg/kg (not to exceed 4 grams). Thereafter, a total daily dose of 100 mg/kg/day (not to exceed 4 grams daily) is recommended." | yes, identical |
| `S1:DOSAGE-PEDIATRIC-meningitis-max-4-grams` | `pediatric.max_daily_dose_mg = 4000` (RULE-008 for pediatric/neonate orders) | same sentence as above: "(not to exceed 4 grams daily)" | yes, identical |
| (context for the envelope; no library value) | | DOSAGE AND ADMINISTRATION, PEDIATRIC PATIENTS: "For the treatment of skin and skin structure infections, the recommended total daily dose is 50 to 75 mg/kg given once a day (or in equally divided doses twice a day). The total daily dose should not exceed 2 grams." · "For the treatment of acute bacterial otitis media, a single intramuscular dose of 50 mg/kg (not to exceed 1 gram) is recommended" · "For the treatment of serious miscellaneous infections other than meningitis, the recommended total daily dose is 50 to 75 mg/kg, given in divided doses every 12 hours. The total daily dose should not exceed 2 grams." | skin and serious-infection sentences: yes, identical. Otitis-media sentence: **not in S2** (S2 is a pharmacy bulk package) |
| `S1:CONTRAINDICATIONS-Premature-neonates` | `neonate.premature_contraindicated_below_pma_weeks = 41` (RULE-014) | CONTRAINDICATIONS, Neonates: "Premature neonates: Ceftriaxone is contraindicated in premature neonates up to a postmenstrual age of 41 weeks (gestational age + chronological age)." | yes ("Ceftriaxone for injection is contraindicated…"; wording only) |
| `S1:CONTRAINDICATIONS-Hyperbilirubinemic` | `neonate.hyperbilirubinemia_contraindicated = yes` (RULE-015) | CONTRAINDICATIONS, Neonates: "Hyperbilirubinemic neonates: Hyperbilirubinemic neonates should not be treated with ceftriaxone. Ceftriaxone can displace bilirubin from its binding to serum albumin, leading to a risk of bilirubin encephalopathy in these patients." | yes ("…treated with ceftriaxone for injection"; wording only) |
| `S1:CONTRAINDICATIONS-Neonates-calcium-IV` | `neonate.calcium_iv_contraindicated = yes` (RULE-016); `neonate.max_age_days = 28` (RULE-013, the label's "(≤ 28 days)") | CONTRAINDICATIONS, Neonates Requiring Calcium Containing IV Solutions: "Ceftriaxone is contraindicated in neonates (≤ 28 days) if they require (or are expected to require) treatment with calcium-containing IV solutions, including continuous calcium-containing infusions such as parenteral nutrition because of the risk of precipitation of ceftriaxone-calcium (see CLINICAL PHARMACOLOGY, WARNINGS and DOSAGE AND ADMINISTRATION)." Repeated in DOSAGE AND ADMINISTRATION, NEONATES. | yes ("Ceftriaxone for injection is contraindicated…" in CONTRAINDICATIONS; identical in DOSAGE AND ADMINISTRATION) |

**Interpretations (TrueDraw choices, not label text). Reviewer decision 2026-11-29: 1–4 and 6 accepted; 5 accepted with the IM case relabelled as a POLICY anchor.**

1. **Indication not modelled; upper envelope.** S1 gives paediatric doses per indication. Orders carry no indication, so RULE-012/RULE-008 enforce the largest label limits (100 mg/kg, not to exceed 4 g, from the meningitis sentence). A dose that passes may still exceed the limit for a specific indication (e.g. 75 mg/kg and 2 g for skin infections); every finding says "indication not modelled". The initial meningitis dose and the daily dose share the same limits, so one check covers both.
2. **Neonates use the paediatric dose limits.** S1's NEONATES subsection gives no doses, and Pediatric Use states that the established dosages are those in DOSAGE AND ADMINISTRATION, so neonatal orders are checked against the PEDIATRIC PATIENTS limits.
3. **"Up to a postmenstrual age of 41 weeks"** is implemented as contraindicated while PMA < 41w0d (PMA = gestational age in whole weeks × 7 + age in days), so 41w0d passes. This applies whenever premature = yes, including ex-premature infants older than 28 days whose PMA is still below 41 weeks. Prematurity itself is stated by the pharmacist on the order (S1 does not define it).
4. **Neonate = ≤ 28 days (S1).** RULE-013 rejects an order whose declared population disagrees with age in days; RULE-015/016 also apply to any patient ≤ 28 days whatever the declared population. S1 gives no adult/paediatric age boundary, so the pharmacist declares that population.
5. **RULE-016 IM case is TrueDraw policy, not label text** (`POLICY:neonate-calcium-IM-caution`). S1 says "There have been no reports of an interaction between ceftriaxone and oral calcium-containing products or interaction between intramuscular ceftriaxone and calcium-containing products (IV or oral)." The contraindication sentence names no route, and TrueDraw blocks IM orders too, by caution. For IV orders the finding cites `S1:CONTRAINDICATIONS-Neonates-calcium-IV`. For IM orders it cites the POLICY anchor, and the message reads "neonate needs Ca IV; label notes no reported IM-Ca interaction; TrueDraw blocks by caution". (In practice the simulated cell prepares IV only.)
6. **Unknown is not "no".** A neonatal order that does not state prematurity, hyperbilirubinemia and calcium-containing IV need fails RULE-011 (`UNABLE_TO_DETERMINE`). So does a paediatric order that omits prematurity while PMA could still be below 41 weeks, or omits weight or age.
7. **Not modelled:** the 60-minute neonatal infusion time (administration, outside the compounding cell), hypersensitivity, and the sequential-administration/line-flush guidance.

## S2 — Ceftriaxone for Injection, Pharmacy Bulk Package (Hospira) — corroborating source

| Field | Value |
|---|---|
| Set ID | `36c07ebf-b091-483e-b2c4-f0fc0c2b4186` |
| SPL version | 5, effective 2026-11-12 |
| Retrieved | 2026-11-29, DailyMed v2 SPL XML |
| SHA-256 | `58dc7558ca45d5877389b3a85735d1a34ca14ab00e23246c69118662daaea1a6` |

This label contains the same lidocaine contraindication, calcium warning, adult maximum of 4 grams and 10–40 mg/mL sentence. It also contains the paediatric/neonatal sentences marked "yes" in the table above. It is used only as corroboration; no library value cites S2 alone.

## POLICY anchors (TrueDraw scope decisions, not clinical facts)

| Anchor | Meaning |
|---|---|
| `POLICY:library-scope` | A population not listed for the product (or unknown) fails RULE-003. Replaces `POLICY:adult-only-scope` (removed 2026-11-29: the library now covers pediatric and neonate from S1). |
| `POLICY:neonate-calcium-IM-caution` | RULE-016 for IM orders: a neonate requiring calcium-containing IV solutions is blocked for IM too, by caution. The label notes no reported IM–calcium interaction; this is a TrueDraw decision (reviewer, 2026-11-29). |
| `POLICY:required-patient-data` | RULE-011: the patient facts a paediatric/neonatal order must state (see interpretation 6). Requiring a fact is a TrueDraw safety decision; the facts themselves come from S1. |
| `POLICY:pharmacist-gate` | An order must carry a demo pharmacist identity (`PHARM-` prefix) to pass RULE-001. It is a demo identity, not authentication. |

## Engineering values that are NOT clinical (in QNX code, labelled at the point of use)

| Value | Where | Status |
|---|---|---|
| Fluid density 1.000 g/mL | `qnx/interlock/interlock.c` (expected mass), `qnx/plant/plant.c` (simulated truth) | **ASSUMED** — not sourced. The plant and interlock share this assumption (common cause); a sourced density for the reconstituted solution is Phase F work. |
| Syringe tare 20.000 g | as above | **SYNTHETIC** |
| Mass tolerance 2% of fluid mass | `interlock -t` (ppm) | **ENGINEERING DEMO THRESHOLD**, not a clinical acceptance criterion |
| Plunger force limit 20 N (one value: controller SAFE_STOP and interlock trip; also shown on the console) | `shared/ipc/td_ipc.h` `TD_PLUNGER_FORCE_LIMIT_MN` | **ENGINEERING THRESHOLD** for the simulated stuck-plunger fault |

## Drug names on screen: Tall Man lettering (verified 2026-11-30)

Tall Man lettering is used only where the official list includes the name. Checked against ISMP, *FDA and ISMP Lists of
Look-Alike Drug Names with Recommended Tall Man (Mixed Case) Letters* (© 2023 ISMP),
https://online.ecri.org/hubfs/ISMP/Resources/ISMP_Look-Alike_Tallman_Letters.pdf (accessed 2026-11-29):

| Name in TrueDraw | On FDA list (Table 1)? | On ISMP list (Table 2)? | Shown as |
|---|---|---|---|
| ceftriaxone | No | **Yes**: cefTRIAXone (look-alike with ceFAZolin, cefoTEtan, cefOXitin, cefTAZidime) | cefTRIAXone |
| lidocaine | No | No | Lidocaine |
| sodium chloride | No | No | Sodium chloride |

Where used: console (`console/src/domain.tsx` `DrugName`, 2D/3D vial labels) and the certificate/audit page
(`tools/replay.py`). Machine identifiers (barcodes, product ids) are unchanged.

## Review log

| Date | Reviewer | Scope | Outcome |
|---|---|---|---|
| 2026-11-29 | Ayomide Oluwadare, final-year pharmacy student, University of Ibadan | Reviewed S1 ceftriaxone record including paediatric/neonatal scope | Approved with changes |
