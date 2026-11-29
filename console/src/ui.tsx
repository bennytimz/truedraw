import type { ReactNode } from "react";

export const SAFETY = new Set(["INHIBITED", "SAFE_STOP", "ESTOP", "QUARANTINE", "FAULT", "RECOVERY_RECONCILIATION"]);
export const FAULTY = new Set(["SAFE_STOP", "ESTOP", "FAULT", "TRIPPED"]);
export const HOLD = new Set(["QUARANTINE", "RECOVERY_RECONCILIATION", "INHIBITED"]);

/** Status tone: red ONLY for faults/alarms; amber for holds needing a human; teal for the one active/ok accent. */
export function tone(state: string | undefined): "fault" | "hold" | "active" | "neutral" {
  if (!state) return "neutral";
  if (FAULTY.has(state)) return "fault";
  if (state === "QUARANTINE" || state === "RECOVERY_RECONCILIATION") return "hold";
  if (state === "ARMED" || state === "RELEASED") return "active";
  return "neutral";
}

export function Pill({ state, stale }: { state?: string; stale?: boolean }) {
  return <span className={`pill ${stale ? "stale" : tone(state)}`}>{state ?? "—"}</span>;
}

/** Origin tag: where a value comes from. SIM = simulated plant; SW = QNX software state; DERIVED = computed from others. */
export function Origin({ o }: { o: "SIM" | "SIM TRUTH" | "SW" | "DERIVED" | "MEASURED (SIM)" }) {
  return <span className="origin" title={ORIGIN_HELP[o]}>{o}</span>;
}
const ORIGIN_HELP: Record<string, string> = {
  SIM: "Value produced by the simulated plant, read through a QNX driver/IPC",
  "SIM TRUTH": "Internal state of the simulated plant; a real controller could not observe this directly",
  SW: "State reported by a QNX software component",
  DERIVED: "Computed from other values (formula shown)",
  "MEASURED (SIM)": "Measured by the (simulated) load cell",
};

/** A number with its unit, monospaced digits; STALE or NO DATA replaces the value, never an old value shown as current. */
export function Val({ v, unit, digits = 0, stale, nodata }: { v?: number | null; unit: string; digits?: number; stale?: boolean; nodata?: string }) {
  // a source that answered with an error is a fault (red); no line at all is staleness (grey)
  if (nodata) return <span className={`val nodata ${nodata === "no line" ? "noline" : ""}`}>NO DATA <small>{nodata}</small></span>;
  const txt = v === undefined || v === null || !isFinite(v) ? "—" : v.toLocaleString("en-GB", { minimumFractionDigits: digits, maximumFractionDigits: digits });
  return <span className={`val ${stale ? "is-stale" : ""}`}>{txt}<span className="unit">{unit}</span>{stale && <span className="stale-tag">STALE</span>}</span>;
}

export function Panel({ title, children, dark, right }: { title: string; children: ReactNode; dark?: boolean; right?: ReactNode }) {
  return (
    <section className={`panel ${dark ? "dark" : ""}`}>
      <header><h2>{title}</h2>{right}</header>
      {children}
    </section>
  );
}

export function Row({ k, children }: { k: string; children: ReactNode }) {
  return <div className="row"><span className="k">{k}</span><span className="v">{children}</span></div>;
}
