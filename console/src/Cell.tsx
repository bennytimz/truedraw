import { lazy, Suspense } from "react";
import type { Order, Telemetry } from "./types";
import { ok } from "./telemetry";
import { KV, Origin, Section, State, Val, nodataOf } from "./ui";
import { Balance } from "./Balance";
import { SyringeRule } from "./SyringeRule";
import { DrugName, fluidOf, reasonList, toneOfIlk, words } from "./domain";
import { fk, stationPoint } from "./twin/geometry";

const Twin = lazy(() => import("./twin/Twin"));   // three.js loads only when the 3D view is opened
const HIST = ["< 50 µs", "< 100 µs", "< 250 µs", "< 500 µs", "< 1 ms", "< 2 ms", "< 5 ms", "≥ 5 ms"];

/** Which fluid the syringe holds, from the step the controller reports (the simulation tracks volume, not composition). */
function syringeFluid(t: Telemetry) {
  const c = ok(t.ctrl) ? t.ctrl : undefined, kit = ok(t.kit) ? t.kit : undefined, arm = ok(t.arm) ? t.arm : undefined;
  if (!arm || arm.syringe_ul <= 0) return "none" as const;
  return c?.state === "RECONSTITUTE" ? fluidOf(kit?.diluent) : "ceftriaxone";
}

export function Cell({ t, stale, ageMs, view3d, setView3d, orders, run, busy, readonly }: {
  t: Telemetry; stale: boolean; ageMs: number; view3d: boolean; setView3d: (on: boolean) => void; orders: Order[];
  run: (a: string) => void; busy: boolean; readonly: boolean;
}) {
  const arm = ok(t.arm) ? t.arm : undefined;
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  void orders;
  const target = c?.final_volume_ul || undefined;   // the order the controller holds, from telemetry
  return (
    <div className="cell-layout">
        <div className="hood-frame">
          <div className="hood-toolbar">
            <span className="hood-title">Simulated compounding cell</span>
            <div className="seg" role="group" aria-label="View">
              <button aria-pressed={!view3d} className={!view3d ? "on" : ""} onClick={() => setView3d(false)}>2D</button>
              <button aria-pressed={view3d} className={view3d ? "on" : ""} onClick={() => setView3d(true)}>3D</button>
            </div>
          </div>
          {view3d ? <Suspense fallback={<p className="hood-loading">Loading the 3D view</p>}><Twin t={t} stale={stale} /></Suspense> : <Hood t={t} stale={stale} />}
        </div>
        <div className="hero-readouts">
          <div className="readout-cell"><h3 className="ro-h">Balance</h3><Balance t={t} stale={stale} /></div>
          <div className="readout-cell"><h3 className="ro-h">Syringe</h3><SyringeRule ul={arm?.syringe_ul} targetUl={target} fluid={syringeFluid(t)} stale={stale} /></div>
        </div>
      <Instruments t={t} stale={stale} ageMs={ageMs} />
      <LoopPanel t={t} stale={stale} run={run} busy={busy} readonly={readonly} />
    </div>
  );
}

/* ---------------- 2D hood (front elevation), every element from telemetry ---------------- */
const SX = (x: number) => 360 + x * 66;            // scene x (100 mm units) -> svg x
const VIAL_X = { spare: SX(-3.45), diluent: SX(stationPoint(1).x), drug: SX(stationPoint(2).x) };
const SCALE_X = SX(stationPoint(3).x);

function Hood({ t, stale }: { t: Telemetry; stale: boolean }) {
  const arm = ok(t.arm) ? t.arm : undefined, sc = ok(t.scale) ? t.scale : undefined, k = ok(t.ilk) ? t.ilk : undefined;
  const c = ok(t.ctrl) ? t.ctrl : undefined, kit = ok(t.kit) ? t.kit : undefined;
  const tone = toneOfIlk(k?.state, stale);
  const reasons = k?.reasons.split("|") ?? [];
  const f = { plunger: !!arm && (!!arm.plunger_stuck || reasons.includes("FORCE")), scale: !!sc && (!!sc.fault || !!sc.stale), sash: !!arm && !arm.sash_closed, kit: reasons.includes("KIT") };
  const tool = arm ? fk(arm.q1_mdeg, arm.q2_mdeg).tool : undefined;
  const cx = tool ? SX(tool.x) : SX(0);
  const atStation = !!arm && !arm.moving && [1, 2, 3].includes(arm.station);
  const tipY = !arm ? 200 : atStation ? (arm.station === 3 ? 312 : 270) : 200;   // the plant has no vertical axis: two drawn heights
  const synFill = arm ? Math.min(1, Math.max(0, arm.syringe_ul / 60000)) : 0;
  const fluid = syringeFluid(t);
  const sashEdge = arm && !arm.sash_closed ? 118 : 236;   // bottom edge of the glass: lowered (working) or raised (open)
  return (
    <svg viewBox="0 0 720 420" className={`hood ${stale ? "hood-stale" : ""}`} role="img" aria-label="Front view of the simulated laminar-flow cell">
      <defs>
        <pattern id="grille" width="6" height="6" patternUnits="userSpaceOnUse"><rect width="6" height="6" className="g-bg" /><rect x="0" width="2" height="6" className="g-bar" /></pattern>
      </defs>
      {/* cabinet shell, HEPA housing with grille, status light under it */}
      <rect x="20" y="8" width="680" height="404" rx="6" className="shell" />
      <rect x="40" y="18" width="640" height="34" className="hepa" />
      <rect x="44" y="22" width="632" height="26" fill="url(#grille)" />
      <rect x="40" y="52" width="640" height="6" className={`lightbar lb-${tone}`} />
      {/* work zone */}
      <rect x="40" y="58" width="640" height="300" className="workzone" />
      {/* carriage rail */}
      <line x1="60" x2="660" y1="116" y2="116" className="rail" />
      {/* work surface */}
      <rect x="40" y="356" width="640" height="14" className="surface" />
      {/* vial rack: spare (stocked look-alike), diluent and drug slots of the kit */}
      <rect x={VIAL_X.spare - 30} y="340" width={VIAL_X.drug - VIAL_X.spare + 60} height="16" rx="2" className="rack" />
      <Vial x={VIAL_X.spare} id={kit?.spare} fillFrac={kit?.spare ? 1 : undefined} role="Spare" sub="not in kit" fault={false} />
      <Vial x={VIAL_X.diluent} id={kit?.diluent} fillFrac={arm?.diluent_vial_ul !== undefined && kit?.diluent ? arm.diluent_vial_ul / 100000 : undefined} role="Diluent" fault={f.kit} />
      <Vial x={VIAL_X.drug} id={kit?.drug} fillFrac={arm?.drug_vial_ul !== undefined ? arm.drug_vial_ul / 20000 : undefined} role="Drug" fault={false} drug />
      {/* scale */}
      <rect x={SCALE_X - 52} y="336" width="104" height="20" rx="2" className={`scale-body ${f.scale ? "fault" : ""}`} />
      <rect x={SCALE_X - 40} y="328" width="80" height="8" className="scale-pan" />
      <text x={SCALE_X} y="388" className={`hood-num c ${f.scale || !sc ? "bad" : ""}`}>{stale ? "stale" : sc ? `${(sc.mass_ug / 1e6).toFixed(3)} g` : "no data"}</text>
      {f.scale && <text x={SCALE_X} y="404" className="hood-fault c">scale fault</text>}
      {/* output tray */}
      <rect x="606" y="344" width="70" height="12" rx="2" className="tray" />
      <text x="641" y="388" className="hood-label c">Output tray</text>
      {c?.state === "RELEASED" && !stale && <text x="641" y="404" className="hood-label c strong">Released</text>}
      {/* arm carriage + syringe at the tool position from the joint telemetry */}
      {arm && (
        <g className="carriage">
          <rect x={cx - 16} y="106" width="32" height="20" rx="2" className="car" />
          <line x1={cx} x2={cx} y1="126" y2={tipY - 112} className="car-rod" />
          {arm.moving ? <line x1={cx} x2={SX(stationPoint(arm.target_station).x)} y1="98" y2="98" className="move-arrow" markerEnd="url(#ah)" /> : null}
          <Syringe x={cx} tipY={tipY} frac={synFill} fluid={fluid} fault={f.plunger} />
        </g>
      )}
      <defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto"><path d="M0,0 L10,5 L0,10 z" className="ah" /></marker></defs>
      {/* glass sash: drawn closed (low) or raised (open); open = fault */}
      <rect x="40" y="58" width="640" height={sashEdge - 58} className={`sash ${f.sash ? "fault" : ""}`} />
      <line x1="40" x2="680" y1={sashEdge} y2={sashEdge} className={`sash-edge ${f.sash ? "fault" : ""}`} />
      <text x="672" y={sashEdge - 8} className={`hood-label r ${f.sash ? "fault-t" : ""}`}>{arm ? (arm.sash_closed ? "Sash at working height" : "Sash raised: open") : "Sash unknown"}</text>
      {stale && <g><rect x="200" y="170" width="320" height="44" rx="4" className="stale-box" /><text x="360" y="198" className="stale-text c">No fresh telemetry: picture frozen</text></g>}
    </svg>
  );
}

function Vial({ x, id, fillFrac, role, sub, fault, drug }: { x: number; id?: string; fillFrac?: number; role: string; sub?: string; fault: boolean; drug?: boolean }) {
  const h = 66, w = 44, top = 340 - h;
  const frac = fillFrac === undefined ? 0 : Math.max(0, Math.min(1, fillFrac));
  const fl = drug ? "ceftriaxone" : fluidOf(id);
  return (
    <g>
      <rect x={x - w / 2} y={top} width={w} height={h} rx="5" className={`vial ${!id ? "empty" : ""} ${fault ? "fault" : ""}`} />
      <rect x={x - 9} y={top - 9} width="18" height="9" className="vial-cap" />
      {frac > 0 && <rect x={x - w / 2 + 3} y={top + h - 3 - (h - 6) * frac} width={w - 6} height={(h - 6) * frac} rx="2" className={`vial-fluid fl-${fl}`} />}
      {/* paper label on the glass */}
      <rect x={x - 27} y={top + 14} width="54" height="22" rx="1" className={`vial-label ${fault ? "fault" : ""}`} />
      <text x={x} y={top + 29} className="vial-label-t c">{id ? shortName(id) : "empty"}</text>
      <text x={x} y={388} className="hood-label c">{role}</text>
      {sub && <text x={x} y={403} className="hood-label c dim">{sub}</text>}
      {fault && <text x={x} y={404} className="hood-fault c">wrong vial</text>}
    </g>
  );
}
const shortName = (id: string) => { const p = id.split("|")[0]; return p.startsWith("CEFTRIAXONE") ? "cefTRIAXone" : p.startsWith("NACL") ? "NaCl 0.9%" : p.startsWith("LIDO") ? "Lidocaine" : p.slice(0, 9); };

function Syringe({ x, tipY, frac, fluid, fault }: { x: number; tipY: number; frac: number; fluid: string; fault: boolean }) {
  const barrel = 84, top = tipY - 14 - barrel;
  const fillH = barrel * frac;
  return (
    <g>
      <line x1={x} x2={x} y1={tipY - 14} y2={tipY} className="needle" />
      <rect x={x - 9} y={top} width="18" height={barrel} rx="2" className="barrel" />
      {fillH > 0.5 && <rect x={x - 7} y={top + barrel - fillH} width="14" height={fillH} className={`syr-fluid fl-${fluid}`} />}
      {[0.25, 0.5, 0.75].map((g) => <line key={g} x1={x + 4} x2={x + 9} y1={top + barrel * g} y2={top + barrel * g} className="grad" />)}
      <rect x={x - 7} y={top + barrel - fillH - 3} width="14" height="3" className="piston" />
      <line x1={x} x2={x} y1={top - 18} y2={top + barrel - fillH - 3} className={`rod ${fault ? "fault" : ""}`} />
      <rect x={x - 12} y={top - 22} width="24" height="4" className={`thumb ${fault ? "fault" : ""}`} />
      {fault && <text x={x + 16} y={top + 10} className="hood-fault">plunger fault</text>}
    </g>
  );
}

/* ---------------- instrument column ---------------- */
function Instruments({ t, stale, ageMs }: { t: Telemetry; stale: boolean; ageMs: number }) {
  const c = ok(t.ctrl) ? t.ctrl : undefined, k = ok(t.ilk) ? t.ilk : undefined, sc = ok(t.scale) ? t.scale : undefined, arm = ok(t.arm) ? t.arm : undefined;
  const kit = ok(t.kit) ? t.kit : undefined;
  const why = reasonList(k?.reasons);
  const limit = arm?.force_limit_mn;
  return (
    <aside className="instruments" aria-label="Instruments">
      <Section title="Controller" aside={<Origin o="sw" />}>
        <KV k="State"><State s={c?.state} kind="ctrl" stale={stale} /></KV>
        <KV k="Order"><span className="ellip">{c?.order || "None"}</span></KV>
        <KV k="Last event"><span className="ellip small" title={c?.last}>{c?.last ?? "–"}</span></KV>
        <KV k="Journal"><Val v={c?.journal_records} unit="records" stale={stale} w={5} /></KV>
      </Section>
      <Section title="Interlock" aside={<Origin o="sw" />}>
        <KV k="State"><State s={k?.state} kind="ilk" stale={stale} /></KV>
        <KV k="Why">{why.length ? <span className="small">{why.join("; ")}</span> : <span className="small muted">{k?.state === "ARMED" ? "All checks hold" : k?.state === "INHIBITED" ? "No order armed" : "–"}</span>}</KV>
        <KV k="Permits"><span className="pair"><Val v={k?.permit_ok} unit="granted" stale={stale} /><Val v={k?.permit_denied} unit="denied" stale={stale} /></span></KV>
        <KV k="Trips"><Val v={k?.trips} stale={stale} w={3} /></KV>
      </Section>
      <Section title="Sensors" aside={<span className="small muted">Telemetry age <Val v={isFinite(ageMs) ? Math.max(0, ageMs) : undefined} unit="ms" w={4} /></span>}>
        <KV k="Scale"><Val v={sc ? sc.mass_ug / 1e6 : undefined} unit="g" digits={3} stale={stale || !!sc?.stale} nodata={nodataOf(t.scale)} w={7} /><Origin o="measured" /></KV>
        <KV k="Sample age"><Val v={sc ? sc.age_ns / 1e6 : undefined} unit="ms" digits={1} stale={stale} nodata={nodataOf(t.scale)} w={5} />{sc?.fault ? <span className="flag fault">Driver fault</span> : sc?.stale ? <span className="flag">Last read failed</span> : null}</KV>
        <KV k="Plunger force"><Val v={arm ? arm.force_mn / 1000 : undefined} unit="N" digits={2} stale={stale} nodata={nodataOf(t.arm)} w={5} /><span className="small muted">limit {limit ? (limit / 1000).toFixed(0) : "–"} N</span></KV>
        <KV k="Sash">{arm ? (arm.sash_closed ? "Closed" : <span className="fault-t">Open</span>) : "–"}<Origin o="sim" /></KV>
        <KV k="Kit"><span className="kit-line"><DrugName id={kit?.drug} strength={false} /> with <DrugName id={kit?.diluent} /></span></KV>
      </Section>
    </aside>
  );
}

function LoopPanel({ t, stale, run, busy, readonly }: { t: Telemetry; stale: boolean; run: (a: string) => void; busy: boolean; readonly: boolean }) {
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  const w = c?.win;
  const age = w?.age_ns !== undefined ? w.age_ns / 1e9 : undefined;
  return (
    <div className="loop-panel">
      <Section title="Control loop" className="loop-sec" aside={<button className="btn quiet" disabled={busy || readonly} onClick={() => run("reset-loop-stats")} title="Start a new timing window at the next tick. The since-start totals are kept and the closed window is logged.">Reset window</button>}>
        <KV k="Period"><Val v={c ? c.period_ns / 1e6 : undefined} unit="ms" stale={stale} w={3} /></KV>
        <KV k="This window" hint={w ? `${w.ticks.toLocaleString("en-GB")} ticks` : undefined}><span className="pair"><Val v={age} unit="s long" stale={stale} /><Val v={w?.overruns} unit="overruns" stale={stale} /></span></KV>
        <KV k="Worst tick"><span className="pair"><Val v={w ? w.max_exec_ns / 1e6 : undefined} unit="ms run" digits={1} stale={stale} /><Val v={w ? w.max_late_ns / 1e6 : undefined} unit="ms late" digits={1} stale={stale} /></span></KV>
        <KV k="Host paused guest" hint="A priority-60 probe on each virtual CPU saw no CPU time for 2 ms or more: the host machine paused the virtual machine">
          <span className="pair"><Val v={w?.stalls} unit="times" stale={stale} /><Val v={w?.stall_max_ns !== undefined ? w.stall_max_ns / 1e6 : undefined} unit="ms max" digits={1} stale={stale} /></span></KV>
        {w && w.max_exec_ns > 3e6 && <p className="small muted worst">Slowest tick ({words(w.worst_state).toLowerCase()}): {breakdown(w)}</p>}
        <KV k="Since start"><span className="pair"><Val v={c?.ticks} unit="ticks" stale={stale} /><Val v={c?.overruns} unit="overruns" stale={stale} /></span></KV>
        <LogHist h={w?.late_hist ?? c?.late_hist} />
        <p className="small muted loop-line">Wake-up lateness of the 20 ms SCHED_FIFO loop, log scale. Virtual-machine figures, not hardware guarantees.</p>
        <details className="about small">
          <summary>About these numbers</summary>
          <p>Below 1–2 ms, lateness is the target's 1 ms clock tick, not load. Each window starts on a tick boundary when you press Reset window; the since-start totals are never reset, and every closed window is written to the controller log.</p>
          <p>A guest-stall probe (one priority-60 thread per virtual CPU, 1 ms period) records every moment a CPU ran nothing for 2 ms or more. No guest thread can delay a priority-60 thread that long, so the host paused the virtual CPU. The slowest tick's time is split into that pause and real time in IPC, device calls and logging. Spikes of tens of milliseconds line up with these pauses; a kernel trace of a slow idle tick showed every guest thread running several times slower at once, which is the host time-slicing the virtual CPUs (docs/evidence/timing-report.md).</p>
          <p>For a clean recording: close other applications on the laptop, press Reset window, and let it run before reading the figures. Viewing on a phone adds no measurable load.</p>
        </details>
      </Section>
    </div>
  );
}

function breakdown(w: NonNullable<import("./types").Ctrl["win"]>) {
  const parts: [string, number][] = [["/dev/arm", w.worst_arm_ns], ["interlock and rules IPC", w.worst_ipc_ns], ["/dev/scale", w.worst_scale_ns], ["log write", w.worst_log_ns], ["lock wait", w.worst_lock_ns]];
  const known = parts.reduce((a, [, v]) => a + v, 0);
  const rest = Math.max(0, w.max_exec_ns - known);
  const ms = (v: number) => `${(v / 1e6).toFixed(1)} ms`;
  const txt = [...parts.filter(([, v]) => v > 2e5).map(([n, v]) => `${n} ${ms(v)}`), `own work or preemption ${ms(rest)}`].join(", ");
  const st = w.worst_stall_ns ?? 0;
  return st > 5e5 ? `${txt}. ${ms(st)} of this tick fell inside a host pause of the guest (overlapping the items above).` : `${txt}. No host pause of 2 ms or more was detected during it.`;
}

function LogHist({ h }: { h?: number[] }) {
  const max = Math.max(1, ...(h ?? [1]));
  const L = (n: number) => Math.log10(n + 1) / Math.log10(max + 1);
  return (
    <div className="loghist" role="img" aria-label={h ? `Lateness histogram: ${h.map((n, i) => `${HIST[i]} ${n}`).join(", ")}` : "No data"}>
      {HIST.map((lbl, i) => (
        <div key={lbl} className="lh-col">
          <span className="lh-n num">{h ? h[i] : "–"}</span>
          <div className="lh-track"><div className={`lh-bar ${i >= 6 ? "late" : ""}`} style={{ height: h ? `${Math.max(h[i] ? 3 : 0, 100 * L(h[i]))}%` : 0 }} /></div>
          <span className="lh-l">{lbl}</span>
        </div>
      ))}
    </div>
  );
}
