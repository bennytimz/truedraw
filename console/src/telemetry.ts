import { useEffect, useState } from "react";
import type { Telemetry, ActionResult } from "./types";

export const STALE_MS = 1000; // a line older than this (host receive time) is shown as STALE, never as current

/** A telemetry line plus the BROWSER's own arrival time (performance.now()). Age is always measured with the browser's
 *  clock: comparing the bridge's wall-clock (rx_ms) with a phone's clock would show live data as STALE (or stale data as live)
 *  whenever the two clocks differ. */
export type Sample = { t: Telemetry; at: number };
type Listener = (s: Sample) => void;
const listeners = new Set<Listener>();
/** Subscribe to every telemetry line as it arrives (used by the 3D view, which keeps its own short history). */
export function onSample(cb: Listener): () => void { listeners.add(cb); return () => listeners.delete(cb); }

export function useTelemetry(): { t: Telemetry; ageMs: number } {
  const [t, setT] = useState<Telemetry>({ link: "down" });
  const [at, setAt] = useState<number | undefined>(undefined);
  const [now, setNow] = useState(performance.now());
  useEffect(() => {
    const es = new EventSource("/api/stream");
    es.onmessage = (e) => {
      try {
        const j = JSON.parse(e.data) as Telemetry; const a = performance.now();
        setT(j); setAt(j.link === "up" ? a : undefined);
        listeners.forEach((l) => l({ t: j, at: a }));
      } catch { /* ignore malformed line */ }
    };
    es.onerror = () => { setT((p) => ({ ...p, link: "down" })); listeners.forEach((l) => l({ t: { link: "down" }, at: performance.now() })); };
    const iv = setInterval(() => setNow(performance.now()), 250);
    return () => { es.close(); clearInterval(iv); };
  }, []);
  const ageMs = at !== undefined ? now - at : Infinity;
  return { t, ageMs };
}

export async function runAction(action: string): Promise<ActionResult> {
  const r = await fetch("/api/action", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ action }) });
  const j = await r.json();
  if (!r.ok) return { action, label: action, rc: -1, output: j.error ?? `HTTP ${r.status}`, findings: [], ms: 0, at: Date.now() };
  return { ...j, at: Date.now() };
}

export function ok<T extends { ok: 1 }>(x: T | { ok: 0; errno: number } | undefined): x is T {
  return !!x && x.ok === 1;
}
