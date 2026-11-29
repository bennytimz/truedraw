// Plain-language vocabulary for the console. Machine identifiers (state enums, reason bits, barcodes) stay available
// in tooltips and raw panels; people read sentences.
import type { ReactNode } from "react";

/** Controller states in sentence case. The enum is kept in the title attribute where it is shown. */
export const STATE_WORDS: Record<string, string> = {
  BOOT: "Booting", SELF_TEST: "Self-test", HOMING: "Homing", IDLE: "Idle", ORDER_PENDING: "Order received",
  PHARMACIST_REVIEW: "Pharmacist review", RULE_CHECK: "Rule check", VERIFY_KIT: "Kit check", RECONSTITUTE: "Reconstituting",
  DRAW: "Drawing", WEIGH: "Weighing", INDEPENDENT_CHECK: "Independent check", RELEASE_READY: "Release ready",
  RELEASED: "Released", INHIBITED: "Inhibited", SAFE_STOP: "Safe stop", ESTOP: "Emergency stop", QUARANTINE: "Quarantine",
  FAULT: "Fault", RECOVERY_RECONCILIATION: "Recovery: reconciling",
  ARMED: "Armed", TRIPPED: "Tripped",
};
export const words = (s?: string) => (s ? STATE_WORDS[s] ?? s.toLowerCase().replace(/_/g, " ") : "Unknown");

/** Interlock reason bits (core/td_interlock.c) as plain words. */
export const REASON_WORDS: Record<string, string> = {
  NO_RULE_PASS: "no rule-engine pass for this order", KIT: "kit identity does not match the order", SASH_OPEN: "sash open",
  SCALE_STALE: "scale reading stale", HB_STALE: "controller heartbeat late", TRIPPED: "tripped", NOT_ARMED: "not armed",
  WRONG_ORDER: "permit for a different order", WRONG_SEQ: "permit from an earlier arming", EXPIRED: "permit expired",
  NO_REQUEST: "no arming request", MASS: "independent mass cross-check failed", FORCE: "plunger force over the limit",
  CTRL_STOP: "controller reported a safety stop", RESTARTED: "interlock restarted: needs an operator reset",
};
export function reasonList(r?: string): string[] {
  if (!r || r === "NONE") return [];
  return r.split("|").filter((x) => x && x !== "TRIPPED").map((x) => REASON_WORDS[x] ?? x.toLowerCase().replace(/_/g, " "));
}

export type SafetyTone = "armed" | "inhibited" | "tripped" | "unknown";
export const toneOfIlk = (s?: string, stale?: boolean): SafetyTone =>
  stale || !s ? "unknown" : s === "ARMED" ? "armed" : s === "TRIPPED" ? "tripped" : s === "INHIBITED" ? "inhibited" : "unknown";
/** Controller states that are safety states: shown with the interlock's signal colours. */
export const toneOfCtrl = (s?: string, stale?: boolean): SafetyTone =>
  stale || !s ? "unknown" : ["SAFE_STOP", "ESTOP", "FAULT"].includes(s) ? "tripped" : ["QUARANTINE", "INHIBITED", "RECOVERY_RECONCILIATION"].includes(s) ? "inhibited" : "unknown";

/** Drug and diluent names from barcodes/product ids. Tall Man lettering ONLY where the ISMP list includes the name:
 *  "cefTRIAXone" is on ISMP's list (Table 2, look-alike with ceFAZolin, cefoTEtan, cefOXitin, cefTAZidime; ISMP 2023,
 *  docs/clinical/sources.md). Lidocaine and sodium chloride are on neither the FDA nor the ISMP list: plain lettering. */
export function DrugName({ id, strength = true }: { id?: string; strength?: boolean }): ReactNode {
  const p = (id ?? "").split("|")[0];
  if (p.startsWith("CEFTRIAXONE")) return <span className="drug">cef<b>TRIAX</b>one{strength && p.endsWith("-1G") ? " 1 g vial" : ""}</span>;
  if (p.startsWith("NACL")) return <span className="drug">Sodium chloride 0.9 %</span>;
  if (p.startsWith("LIDO")) return <span className="drug">Lidocaine 1 %</span>;
  return <span className="drug">{p || "Empty"}</span>;
}
export const fluidOf = (id?: string): "ceftriaxone" | "nacl" | "lidocaine" | "none" => {
  const p = (id ?? "").split("|")[0];
  return p.startsWith("CEFTRIAXONE") ? "ceftriaxone" : p.startsWith("NACL") ? "nacl" : p.startsWith("LIDO") ? "lidocaine" : "none";
};
export const lotOf = (bc?: string) => { const m = /LOT=([^|]+)/.exec(bc ?? ""); return m?.[1] ?? ""; };
export const expOf = (bc?: string) => { const m = /EXP=([^|]+)/.exec(bc ?? ""); return m?.[1] ?? ""; };

/** Engineering demonstration threshold, NOT a clinical acceptance criterion. Mirrors TD_GRAV_TOLERANCE_PPM_DEFAULT in
 *  core/td_grav.h; tests/host/test_console_constants.py fails if the two differ. */
export const TOLERANCE_PPM = 20000;
export const DISCLAIMER = "TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.";
