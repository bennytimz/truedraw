import { useEffect, useState } from "react";
import type { ActionResult, Order } from "./types";
import { useTelemetry, runAction, ok, STALE_MS } from "./telemetry";
import { Queue } from "./Queue";
import { Verify } from "./Verify";
import { Cell } from "./Cell";
import { FaultLab } from "./FaultLab";
import { Audit } from "./Audit";
import { Pill } from "./ui";

const SCREENS = ["Order queue", "Verify", "Cell", "Fault lab", "Certificate & replay"] as const;
type Screen = (typeof SCREENS)[number];
const DISCLAIMER = "TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.";

export default function App() {
  const slug = (x: string) => x.toLowerCase().replace(/[^a-z]+/g, "-").replace(/-$/, "");
  const hashParts = () => location.hash.slice(1).split("/");       // "#cell/3d" opens the Cell screen on the 3D view
  const fromHash = () => SCREENS.find((x) => slug(x) === hashParts()[0]) ?? "Cell";
  const [screen, setScreenState] = useState<Screen>(fromHash());
  const [view3d, setView3dState] = useState(hashParts()[1] === "3d");   // 2D is always the default
  const setScreen = (x: Screen) => { location.hash = slug(x); setScreenState(x); setView3dState(false); };
  const setView3d = (on: boolean) => { location.hash = on ? "cell/3d" : "cell"; setView3dState(on); };
  useEffect(() => { const f = () => { setScreenState(fromHash()); setView3dState(hashParts()[1] === "3d"); }; addEventListener("hashchange", f); return () => removeEventListener("hashchange", f); }, []);
  const { t, ageMs } = useTelemetry();
  const [orders, setOrders] = useState<Order[]>([]);
  const [busy0, setBusy] = useState(false);
  const [readonly, setReadonly] = useState(false);
  useEffect(() => { fetch("/api/mode").then((r) => r.json()).then((j) => setReadonly(!!j.readonly)).catch(() => undefined); }, []);
  const busy = busy0 || readonly;   // a read-only bridge refuses every command: buttons stay disabled
  const [history, setHistory] = useState<ActionResult[]>([]);
  useEffect(() => { fetch("/api/orders").then((r) => r.json()).then(setOrders).catch(() => setOrders([])); }, []);
  const stale = t.link !== "up" || ageMs > STALE_MS;
  const run = async (a: string) => {
    if (readonly) return;
    setBusy(true);
    try { const r = await runAction(a); setHistory((h) => [...h.slice(-30), r]); } finally { setBusy(false); }
  };
  const last = history[history.length - 1];
  const rx = history.filter((h) => h.action === "f3-injection").slice(-1)[0];
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  const k = ok(t.ilk) ? t.ilk : undefined;
  return (
    <div className="app">
      <header className="top">
        <div className="brand"><b>TrueDraw</b><span className="muted">Every dose, measured.</span></div>
        <nav>{SCREENS.map((s) => <button key={s} className={s === screen ? "on" : ""} onClick={() => setScreen(s)}>{s}</button>)}</nav>
        <div className="status">
          <span className="k">Controller</span><Pill state={c?.state} stale={stale} />
          <span className="k">Interlock</span><Pill state={k?.state} stale={stale} />
          <span className={`link ${stale ? "down" : "up"}`} title="Telemetry from the QNX target via tools/bridge.py">
            {t.link !== "up" ? "QNX link down" : stale ? `telemetry ${Math.round(ageMs / 100) / 10} s old` : "QNX live"}
          </span>
        </div>
      </header>
      {readonly && <div className="ro-banner" role="status">Read-only view. This bridge shows live telemetry only; it cannot command the cell. Orders and fault injection are disabled here.</div>}
      <main>
        {screen === "Order queue" && <Queue orders={orders} t={t} stale={stale} run={run} busy={busy} last={last} />}
        {screen === "Verify" && <Verify orders={orders} run={run} busy={busy} last={last} rx={rx} />}
        {screen === "Cell" && <Cell t={t} stale={stale} view3d={view3d} setView3d={setView3d} />}
        {screen === "Fault lab" && <FaultLab t={t} stale={stale} run={run} busy={busy} history={history} />}
        {screen === "Certificate & replay" && <Audit />}
      </main>
      <footer className="foot">{DISCLAIMER} The robot, scale and vials are simulated; control and safety run on QNX 8.0.</footer>
    </div>
  );
}
