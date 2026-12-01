import { useEffect, useState } from "react";
import type { ActionResult, Mode, Order } from "./types";
import { useTelemetry, runAction, STALE_MS } from "./telemetry";
import { Queue } from "./Queue";
import { Verify } from "./Verify";
import { Cell } from "./Cell";
import { FaultLab } from "./FaultLab";
import { Audit } from "./Audit";
import { StatusBar } from "./ui";
import { DISCLAIMER } from "./domain";

const SCREENS = ["Order queue", "Verify", "Cell", "Fault lab", "Certificate"] as const;
type Screen = (typeof SCREENS)[number];
const SLUG: Record<Screen, string> = { "Order queue": "order-queue", Verify: "verify", Cell: "cell", "Fault lab": "fault-lab", Certificate: "certificate" };
/** Phone-width labels: every tab fits on a 360 px screen without truncation or scrolling. */
const SHORT: Record<Screen, string> = { "Order queue": "Queue", Verify: "Verify", Cell: "Cell", "Fault lab": "Faults", Certificate: "Certificate" };
const PHONE = "(max-width: 700px)";
/** Cell view from the hash: "#cell/3d" or "#cell/2d" is an explicit choice; with none, 3D on a phone (the 2D front view
 *  is too small to read at phone width), 2D elsewhere. */
const viewFromHash = (part?: string) => (part === "3d" ? true : part === "2d" ? false : matchMedia(PHONE).matches);

export default function App() {
  const hashParts = () => location.hash.slice(1).split("/");       // "#cell/3d" opens the Cell screen on the 3D view
  const fromHash = (): Screen => (SCREENS.find((x) => SLUG[x] === hashParts()[0] || (x === "Certificate" && hashParts()[0] === "certificate-replay")) ?? "Cell");
  const [screen, setScreenState] = useState<Screen>(fromHash());
  const [view3d, setView3dState] = useState(viewFromHash(hashParts()[1]));
  const setScreen = (x: Screen) => { location.hash = SLUG[x]; setScreenState(x); setView3dState(viewFromHash()); };
  const setView3d = (on: boolean) => { location.hash = on ? "cell/3d" : "cell/2d"; setView3dState(on); };
  useEffect(() => { const f = () => { setScreenState(fromHash()); setView3dState(viewFromHash(hashParts()[1])); }; addEventListener("hashchange", f); return () => removeEventListener("hashchange", f); }, []);
  const { t, ageMs } = useTelemetry();
  const [orders, setOrders] = useState<Order[]>([]);
  const [busy0, setBusy] = useState(false);
  const [mode, setMode] = useState<Mode>({ readonly: false });
  const readonly = mode.readonly;
  useEffect(() => { fetch("/api/mode").then((r) => r.json()).then((j: Mode) => setMode(j)).catch(() => undefined); }, []);
  const busy = busy0 || readonly;   // a read-only bridge refuses every command: buttons stay disabled
  const [history, setHistory] = useState<ActionResult[]>([]);
  useEffect(() => { fetch("/api/orders").then((r) => r.json()).then(setOrders).catch(() => setOrders([])); }, []);
  const stale = t.link !== "up" || ageMs > STALE_MS;
  const run = async (a: string) => {
    if (readonly) return;
    setBusy(true);
    try { const r = await runAction(a); setHistory((h) => [...h.slice(-40), r]); } finally { setBusy(false); }
  };
  const last = history[history.length - 1];
  const rx = history.filter((h) => h.action === "f3-injection" || h.action === "f3-llm").slice(-1)[0];   // the latest draft, either drafter
  return (
    <div className="app">
      <StatusBar t={t} stale={stale} />
      <header className="top">
        <div className="brand"><span className="wordmark">TrueDraw</span><span className="tagline">Every dose, measured.</span></div>
        <nav aria-label="Screens">{SCREENS.map((s) => <button key={s} aria-current={s === screen ? "page" : undefined} onClick={() => setScreen(s)} aria-label={s}><span className="nav-long">{s}</span><span className="nav-short" aria-hidden="true">{SHORT[s]}</span></button>)}</nav>
        <span className={`link ${stale ? "down" : "up"}`} title="Telemetry from the QNX target via tools/bridge.py">
          <span className="link-dot" aria-hidden="true" />{t.link !== "up" ? "QNX link down" : stale ? `Telemetry ${(ageMs / 1000).toFixed(1)} s old` : "QNX live"}
        </span>
      </header>
      {readonly && <p className="ro-banner" role="status">Read-only view: live telemetry only. This bridge cannot command the cell, so orders and fault injection are switched off here.</p>}
      <main id="main">
        {screen === "Order queue" && <Queue orders={orders} t={t} stale={stale} run={run} busy={busy} last={last} />}
        {screen === "Verify" && <Verify orders={orders} run={run} busy={busy} last={last} rx={rx} llm={!!mode.llm_available} />}
        {screen === "Cell" && <Cell t={t} stale={stale} ageMs={ageMs} view3d={view3d} setView3d={setView3d} orders={orders} run={run} busy={busy} readonly={readonly} />}
        {screen === "Fault lab" && <FaultLab t={t} stale={stale} run={run} busy={busy} history={history} />}
        {screen === "Certificate" && <Audit />}
      </main>
      <footer className="foot"><p className="disclaimer">{DISCLAIMER}</p><p>The robot, scale and vials are simulated. Control and safety software run on QNX 8.0 in a virtual machine.</p></footer>
    </div>
  );
}
