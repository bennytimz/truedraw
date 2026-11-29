import { useEffect, useState } from "react";
import type { Telemetry, ActionResult } from "./types";

export const STALE_MS = 1000; // a line older than this (host receive time) is shown as STALE, never as current

export function useTelemetry(): { t: Telemetry; ageMs: number } {
  const [t, setT] = useState<Telemetry>({ link: "down" });
  const [now, setNow] = useState(Date.now());
  useEffect(() => {
    const es = new EventSource("/api/stream");
    es.onmessage = (e) => { try { setT(JSON.parse(e.data)); } catch { /* ignore malformed line */ } };
    es.onerror = () => setT((p) => ({ ...p, link: "down" }));
    const iv = setInterval(() => setNow(Date.now()), 250);
    return () => { es.close(); clearInterval(iv); };
  }, []);
  const ageMs = t.rx_ms ? now - t.rx_ms : Infinity;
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
