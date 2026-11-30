import type { ReactNode } from "react";
import type { Telemetry } from "./types";
import { ok } from "./telemetry";
import { reasonList, toneOfIlk, toneOfCtrl, words, type SafetyTone } from "./domain";

/** Signature element 1: the hood's status light, full width at the top of every screen. Interlock state in colour and
 *  plain words. Grey when there is no live telemetry: a stale light never shows a colour it cannot vouch for. */
export function StatusBar({ t, stale }: { t: Telemetry; stale: boolean }) {
  const k = ok(t.ilk) ? t.ilk : undefined;
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  const tone = toneOfIlk(k?.state, stale);
  const why = reasonList(k?.reasons);
  // Inhibited has two faces. At rest (no order in the cell) it is the normal, safe idle state: a calm graphite strip with
  // a small amber dot. Full amber only while an order is actually waiting on the checks, so amber keeps meaning "attention".
  const resting = tone === "inhibited" && !!c && (["IDLE", "BOOT", "SELF_TEST", "HOMING"].includes(c.state) || !c.order);
  let text: string;
  if (tone === "unknown") text = t.link !== "up" ? "No link to the QNX target: interlock state unknown" : "Telemetry is stale: interlock state unknown";
  else if (tone === "armed") text = `Armed for ${c?.order || "the current order"}: motion permitted while every check holds`;
  else if (tone === "tripped") text = `Tripped: ${why[0] ?? "safety condition"}. Motion stopped until an operator reset`;
  else {
    // why it waits: the interlock's live reasons, else the refusal the controller recorded ("interlock refused: KIT (...)")
    const refused = /interlock refused: (.*)$/.exec(c?.last ?? "")?.[1];
    const w = why[0] ?? refused;
    text = resting ? "Inhibited: no order in the cell, no motion permitted" : `Inhibited: ${c?.order || "the order"} is waiting on checks${w ? `. ${w}` : ""}`;
  }
  return (
    <div className={`statusbar sb-${resting ? "rest" : tone}`} role="status" aria-live="polite" title={k ? `interlock ${k.state} ${k.reasons}` : ""}>
      <span className="sb-lamp" aria-hidden="true" />
      <span className="sb-text">{text}</span>
    </div>
  );
}

/** A state shown as a coloured mark plus words. Colour only for safety states; everything else is graphite. */
export function State({ s, kind, stale }: { s?: string; kind: "ilk" | "ctrl"; stale?: boolean }) {
  const tone: SafetyTone = kind === "ilk" ? toneOfIlk(s, stale) : toneOfCtrl(s, stale);
  return (
    <span className={`state st-${stale ? "stale" : tone}`} title={s}>
      <span className="st-mark" aria-hidden="true" />{stale ? "Stale" : words(s)}
    </span>
  );
}

/** Where a value comes from. Kept short and in sentence case. */
export type OriginKind = "sim" | "sim-truth" | "sw" | "derived" | "measured";
const ORIGIN: Record<OriginKind, [string, string]> = {
  sim: ["Simulated", "Produced by the simulated plant and read through a QNX driver or IPC"],
  "sim-truth": ["Sim truth", "Internal state of the simulated plant: a real cell could not observe this directly"],
  sw: ["Software", "State reported by a QNX software component"],
  derived: ["Derived", "Computed from other values; the formula is shown"],
  measured: ["Measured (sim)", "Measured by the simulated load cell through /dev/scale"],
};
export function Origin({ o }: { o: OriginKind }) {
  return <span className="origin" title={ORIGIN[o][1]}>{ORIGIN[o][0]}</span>;
}

/** A measured number with its unit. Fixed width (tabular figures, min width in ch) so live updates never shift layout.
 *  Stale or missing data replaces the value; an old value is never shown as current. */
export function Val({ v, unit, digits = 0, stale, nodata, w }: { v?: number | null; unit?: string; digits?: number; stale?: boolean; nodata?: string; w?: number }) {
  if (nodata) return <span className={`val nodata ${nodata === "no line" ? "" : "err"}`}>No data<small> {nodata}</small></span>;
  const txt = v === undefined || v === null || !isFinite(v) ? "–" : v.toLocaleString("en-GB", { minimumFractionDigits: digits, maximumFractionDigits: digits });
  return (
    <span className={`val ${stale ? "is-stale" : ""}`}>
      <span className="num" style={w ? { minWidth: `${w}ch` } : undefined}>{txt}</span>{unit && <span className="unit">{unit}</span>}
      {stale && <span className="stale-tag">stale</span>}
    </span>
  );
}

export function Section({ title, aside, children, className = "" }: { title: string; aside?: ReactNode; children: ReactNode; className?: string }) {
  return (
    <section className={`sec ${className}`}>
      <header className="sec-h"><h2>{title}</h2>{aside && <div className="sec-aside">{aside}</div>}</header>
      {children}
    </section>
  );
}

export function KV({ k, children, hint }: { k: string; children: ReactNode; hint?: string }) {
  return <div className="kv"><span className="kv-k" title={hint}>{k}</span><span className="kv-v">{children}</span></div>;
}

export const nodataOf = (x: { ok: number; errno?: number } | undefined) => (!x ? "no line" : x.ok ? undefined : `errno ${(x as { errno: number }).errno}`);
