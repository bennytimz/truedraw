import { lazy, Suspense } from "react";
import type { Telemetry } from "./types";
import { ok } from "./telemetry";
import { Panel, Pill, Row, Val, Origin } from "./ui";

const Twin = lazy(() => import("./twin/Twin"));   // three.js is loaded only when the 3D view is opened
const STATIONS = ["HOME", "DILUENT", "DRUG", "SCALE"];
const FORCE_LIMIT_MN = 30000; // interlock force limit (engineering value, qnx/interlock/interlock.c)
const HIST = ["<50 µs", "<100 µs", "<250 µs", "<500 µs", "<1 ms", "<2 ms", "<5 ms", "≥5 ms"];

export function Cell({ t, stale, view3d, setView3d }: { t: Telemetry; stale: boolean; view3d: boolean; setView3d: (on: boolean) => void }) {
  const arm = ok(t.arm) ? t.arm : undefined;
  const sc = ok(t.scale) ? t.scale : undefined;
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  const k = ok(t.ilk) ? t.ilk : undefined;
  const nd = (x: { ok: number; errno?: number } | undefined) => (!x ? "no line" : x.ok ? undefined : `errno ${(x as { errno: number }).errno}`);
  return (
    <div className="grid cell-grid">
      <Panel title="Simulated cell" dark right={
        <span className="view-right">
          <span className="muted">{view3d ? "3D view of telemetry from QNX" : "2D view of telemetry from QNX"} · no motion is computed here</span>
          <span className="seg" role="group" aria-label="View">
            <button className={!view3d ? "on" : ""} onClick={() => setView3d(false)}>2D</button>
            <button className={view3d ? "on" : ""} onClick={() => setView3d(true)}>3D</button>
          </span>
        </span>}>
        {view3d ? <Suspense fallback={<p className="muted small">Loading 3D view…</p>}><Twin t={t} stale={stale} /></Suspense> : <CellSvg t={t} stale={stale} />}
      </Panel>
      <div className="stack">
        <Panel title="Control and safety">
          <Row k="Controller"><Pill state={c?.state} stale={stale} /> <Origin o="SW" /></Row>
          <Row k="Interlock"><Pill state={k?.state} stale={stale} /> <span className="mono small">{k && k.reasons !== "NONE" ? k.reasons : ""}</span></Row>
          <Row k="Order">{c?.order || "—"}</Row>
          <Row k="Last event"><span className="small">{c?.last ?? "—"}</span></Row>
          <Row k="Permits">ok <Val v={k?.permit_ok} unit="" stale={stale} /> · denied <Val v={k?.permit_denied} unit="" stale={stale} /></Row>
          <Row k="Identity rejects"><Val v={k?.identity_rejects} unit="" stale={stale} /></Row>
        </Panel>
        <Panel title="Sensors">
          <Row k="Scale mass"><Val v={sc ? sc.mass_ug / 1e6 : undefined} unit="g" digits={3} stale={stale || !!sc?.stale} nodata={nd(t.scale)} /> <Origin o="MEASURED (SIM)" /></Row>
          <Row k="Scale sample age"><Val v={sc ? sc.age_ns / 1e6 : undefined} unit="ms" digits={1} stale={stale} nodata={nd(t.scale)} /> {sc && (sc.fault ? <span className="pill fault">FAULT</span> : sc.stale ? <span className="pill stale">DRIVER: STALE</span> : null)}</Row>
          <Row k="Plunger force"><Val v={arm ? arm.force_mn / 1000 : undefined} unit="N" digits={2} stale={stale} nodata={nd(t.arm)} /> <Origin o="SIM" /> <span className="muted small">trip at {FORCE_LIMIT_MN / 1000} N (engineering)</span></Row>
          <Row k="Syringe contents"><Val v={arm ? arm.syringe_ul / 1000 : undefined} unit="mL" digits={2} stale={stale} nodata={nd(t.arm)} /> <Origin o="SIM TRUTH" /></Row>
          <Row k="Sash">{arm ? (arm.sash_closed ? "closed" : <span className="pill fault">OPEN</span>) : "—"} <Origin o="SIM" /></Row>
        </Panel>
        <Panel title="Control loop (QEMU/KVM)" right={<span className="muted small">since controller start</span>}>
          <Row k="Period"><Val v={c ? c.period_ns / 1e6 : undefined} unit="ms" stale={stale} /> · ticks <Val v={c?.ticks} unit="" stale={stale} /></Row>
          <Row k="Overruns"><Val v={c?.overruns} unit="" stale={stale} /> · max late <Val v={c ? c.max_late_ns / 1e3 : undefined} unit="µs" stale={stale} /> · max exec <Val v={c ? c.max_exec_ns / 1e3 : undefined} unit="µs" stale={stale} /></Row>
          <Hist h={c?.late_hist} />
          <p className="muted small">Wake-up lateness against the absolute deadline. Target clock tick: 1 ms. Emulator measurements, not hardware guarantees.</p>
        </Panel>
      </div>
    </div>
  );
}

function Hist({ h }: { h?: number[] }) {
  if (!h) return null;
  const total = h.reduce((a, b) => a + b, 0) || 1;
  return (
    <div className="hist">
      {h.map((n, i) => (
        <div key={i} className="hbar">
          <div className="hfill" style={{ height: `${Math.max(2, (100 * n) / total)}%` }} />
          <span className="hn mono">{n}</span>
          <span className="hl">{HIST[i]}</span>
        </div>
      ))}
    </div>
  );
}

function CellSvg({ t, stale }: { t: Telemetry; stale: boolean }) {
  const arm = ok(t.arm) ? t.arm : undefined;
  const sc = ok(t.scale) ? t.scale : undefined;
  const k = ok(t.ilk) ? t.ilk : undefined;
  const x = (s: number) => 90 + s * 170;
  const tripped = k?.state === "TRIPPED";
  return (
    <svg viewBox="0 0 700 330" className={`cellsvg ${stale ? "svg-stale" : ""}`} role="img" aria-label="Simulated cell">
      {/* cabinet */}
      <rect x="20" y="20" width="660" height="270" rx="10" className="cab" />
      <line x1="20" y1="290" x2="680" y2="290" className={arm && !arm.sash_closed ? "sash open" : "sash"} />
      <text x="30" y="310" className="lbl">{arm ? (arm.sash_closed ? "sash closed" : "SASH OPEN") : "sash —"}</text>
      {/* track + stations */}
      <line x1={x(0)} y1="80" x2={x(3)} y2="80" className="track" />
      {STATIONS.map((n, i) => (
        <g key={n}>
          <circle cx={x(i)} cy="80" r="5" className="stn" />
          <text x={x(i)} y="62" className="lbl c">{n}</text>
        </g>
      ))}
      {/* vials */}
      <rect x={x(1) - 18} y="200" width="36" height="60" rx="6" className="vial" />
      <text x={x(1)} y="276" className="lbl c">diluent</text>
      <rect x={x(2) - 18} y="200" width="36" height="60" rx="6" className="vial" />
      <text x={x(2)} y="276" className="lbl c">drug vial</text>
      {/* scale */}
      <rect x={x(3) - 45} y="245" width="90" height="16" rx="3" className="scale" />
      <text x={x(3)} y="236" className={`num c ${sc?.stale || sc?.fault ? "bad" : ""}`}>{sc ? `${(sc.mass_ug / 1e6).toFixed(3)} g` : "NO DATA"}</text>
      {/* arm: drawn AT the reported station; when moving, an arrow to the target (no interpolated position is invented) */}
      {arm && (
        <g>
          {arm.moving ? <line x1={x(arm.station)} y1="100" x2={x(arm.target_station)} y2="100" className="move" markerEnd="url(#ah)" /> : null}
          <rect x={x(arm.station) - 10} y="84" width="20" height="70" rx="3" className={`syr ${tripped ? "trip" : ""}`} />
          <rect x={x(arm.station) - 8} y={152 - Math.min(66, (66 * arm.syringe_ul) / 60000)} width="16" height={Math.min(66, (66 * arm.syringe_ul) / 60000)} className="fluid" />
          <text x={x(arm.station) + 18} y="124" className="lbl">{(arm.syringe_ul / 1000).toFixed(1)} mL</text>
          {arm.plunger_active ? <text x={x(arm.station) + 18} y="140" className="lbl">plunger moving</text> : null}
        </g>
      )}
      <defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto"><path d="M0,0 L10,5 L0,10 z" className="ahead" /></marker></defs>
      {stale && <text x="350" y="175" className="stalebig c">STALE: no fresh telemetry</text>}
    </svg>
  );
}
