import { useEffect, useRef, useState } from "react";
import type { Telemetry } from "../types";
import { ok, onSample } from "../telemetry";
import { Pill, Val, Origin } from "../ui";
import { Track } from "./track";
import { TwinScene, PRESETS, type Preset, type Status, type Lamp } from "./scene";

const FPS_CAP = 30;
const PRESET_LABEL: Record<Preset, string> = { overview: "Overview", syringe: "Syringe", scale: "Scale", vials: "Vial rack" };
const PRESET_HINT: Record<Preset, string> = { overview: "whole cabinet", syringe: "follows the syringe", scale: "load cell and readout", vials: "kit labels (Lidocaine Test)" };

/** Everything the scene shows beyond joint motion comes from the NEWEST telemetry line (raw, not interpolated). */
function statusOf(t: Telemetry, stale: boolean): Status {
  const arm = ok(t.arm) ? t.arm : undefined, sc = ok(t.scale) ? t.scale : undefined, k = ok(t.ilk) ? t.ilk : undefined, c = ok(t.ctrl) ? t.ctrl : undefined, kit = ok(t.kit) ? t.kit : undefined;
  const reasons = k ? k.reasons.split("|") : [];
  const lamp: Lamp = k?.state === "ARMED" ? "armed" : k?.state === "TRIPPED" ? "tripped" : k?.state === "INHIBITED" ? "inhibited" : "unknown";
  const label = (bc?: string) => (bc ? bc.replace(/\|LOT=/, "|LOT ").replace(/\|EXP=/, "|EXP ") : "");
  return {
    lamp, stale, released: c?.state === "RELEASED", sashClosed: arm ? !!arm.sash_closed : true,
    faults: {
      plunger: !!arm && (!!arm.plunger_stuck || reasons.includes("FORCE")),
      scale: !!sc && (!!sc.fault || !!sc.stale),
      sash: !!arm && !arm.sash_closed,
      kit: reasons.includes("KIT"),
    },
    drugLabel: label(kit?.drug), diluentLabel: label(kit?.diluent),
    scaleText: stale ? "STALE" : sc ? `${(sc.mass_ug / 1e6).toFixed(3)} g` : "NO DATA",
  };
}

export default function Twin({ t, stale }: { t: Telemetry; stale: boolean }) {
  const canvas = useRef<HTMLCanvasElement>(null);
  const sceneRef = useRef<TwinScene | null>(null);
  const trackRef = useRef(new Track());
  const [preset, setPreset] = useState<Preset>("overview");
  const [orbit, setOrbit] = useState(() => !matchMedia("(prefers-reduced-motion: reduce)").matches);
  const [err, setErr] = useState<string>();
  const [fps, setFps] = useState<number>();
  const latest = useRef<{ t: Telemetry; stale: boolean }>({ t, stale });
  latest.current = { t, stale };

  // history of real samples (own subscription: the render loop must not depend on React re-renders)
  useEffect(() => onSample(({ t: s }) => {
    const a = ok(s.arm) ? s.arm : undefined;
    if (s.link !== "up" || !a) return;
    trackRef.current.push({ tNs: a.t_ns, q1: a.q1_mdeg, q2: a.q2_mdeg, syringeUl: a.syringe_ul, station: a.station, moving: !!a.moving, plungerActive: !!a.plunger_active });
  }), []);

  // scene + render loop: 30 fps cap, paused while the tab is hidden or the canvas is off-screen
  useEffect(() => {
    const cv = canvas.current!;
    let sc: TwinScene;
    try { sc = new TwinScene(cv); } catch (e) { setErr("WebGL is not available in this browser; use the 2D view."); return; }
    sceneRef.current = sc;
    const lost = (e: Event) => { e.preventDefault(); setErr("The graphics context was lost; switch to 2D and back to reload it."); };
    cv.addEventListener("webglcontextlost", lost);
    let raf = 0, last = 0, visible = true, onScreen = true, frames = 0, tf = performance.now(), beat = 0;
    const loop = (now: number) => {
      raf = requestAnimationFrame(loop);
      if (now - last < 1000 / FPS_CAP - 1) return;
      const dt = last ? now - last : 0; last = now;
      const tr = trackRef.current; tr.advance(dt * 1e6);
      const e = tr.eval();
      sc.setStatus(statusOf(latest.current.t, latest.current.stale));
      if (e.have && !latest.current.stale) sc.render(now, { ...e, have: true });
      else sc.render(now, { q1: 46951, q2: 96828, syringeUl: 0, station: 0, moving: false, plungerActive: false, have: false });   // no data: arm drawn parked, never animated
      frames++;
      if (now - tf > 2000) { setFps(Math.round((frames * 1000) / (now - tf))); frames = 0; tf = now; }
      if (now - beat > 4000) { beat = now; fetch("/api/view3d", { cache: "no-store" }).catch(() => undefined); }   // "3D is rendering" (see tools/bridge.py)
    };
    const run = () => { cancelAnimationFrame(raf); if (visible && onScreen && !document.hidden) { last = 0; raf = requestAnimationFrame(loop); } };
    const onVis = () => run();
    document.addEventListener("visibilitychange", onVis);
    const io = new IntersectionObserver(([en]) => { onScreen = en.isIntersecting; run(); }); io.observe(cv);
    const ro = new ResizeObserver(() => sc.setSize(cv.clientWidth, cv.clientHeight)); ro.observe(cv);
    run();
    return () => { cancelAnimationFrame(raf); document.removeEventListener("visibilitychange", onVis); io.disconnect(); ro.disconnect(); cv.removeEventListener("webglcontextlost", lost); sc.dispose(); sceneRef.current = null; };
  }, []);
  useEffect(() => { sceneRef.current?.setPreset(preset); }, [preset]);
  useEffect(() => { sceneRef.current?.setOrbit(orbit); }, [orbit]);

  const arm = ok(t.arm) ? t.arm : undefined, sc = ok(t.scale) ? t.scale : undefined, c = ok(t.ctrl) ? t.ctrl : undefined, k = ok(t.ilk) ? t.ilk : undefined;
  return (
    <div className="twin">
      <canvas ref={canvas} aria-label="3D view of the simulated cell, driven by QNX telemetry" />
      {err && <div className="twin-err">{err}</div>}
      <div className="twin-top">
        <div className="seg" role="group" aria-label="Camera">
          {PRESETS.map((p) => <button key={p} className={p === preset ? "on" : ""} onClick={() => setPreset(p)} title={PRESET_HINT[p]}>{PRESET_LABEL[p]}</button>)}
        </div>
        <button className={`seg-btn ${orbit ? "on" : ""}`} onClick={() => setOrbit(!orbit)} aria-pressed={orbit} title="Slow automatic camera sweep">Orbit {orbit ? "on" : "off"}</button>
      </div>
      <div className="twin-hud">
        <span><i>Controller</i><Pill state={c?.state} stale={stale} /></span>
        <span><i>Interlock</i><Pill state={k?.state} stale={stale} /></span>
        <span><i>Scale</i><Val v={sc ? sc.mass_ug / 1e6 : undefined} unit="g" digits={3} stale={stale || !!sc?.stale} /></span>
        <span><i>Syringe</i><Val v={arm ? arm.syringe_ul / 1000 : undefined} unit="mL" digits={2} stale={stale} /></span>
        <span><i>Joints</i><Val v={arm ? arm.q1_mdeg / 1000 : undefined} unit="°" digits={1} stale={stale} /> <Val v={arm ? arm.q2_mdeg / 1000 : undefined} unit="°" digits={1} stale={stale} /> <Origin o="SIM" /></span>
        <span><i>Force</i><Val v={arm ? arm.force_mn / 1000 : undefined} unit="N" digits={2} stale={stale} /></span>
        <span><i>Sash</i>{arm ? (arm.sash_closed ? "closed" : <b className="fault-txt">OPEN</b>) : "—"}</span>
      </div>
      {stale && <div className="twin-stale">STALE: no fresh telemetry. The picture is frozen.</div>}
      <p className="twin-foot">
        Numbers are raw telemetry. Joint angles, plunger and scale are simulated values from the QNX plant; nothing is computed here.
        To look smooth, the geometry runs about 0.2 s behind the numbers and moves between two consecutive real samples; it never extrapolates.
        Cabinet light: teal ARMED, amber INHIBITED, red TRIPPED. Faults flash the affected part.{fps ? ` Rendering ${fps} fps (cap ${FPS_CAP}).` : ""}
      </p>
    </div>
  );
}
