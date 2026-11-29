import type { ActionResult, Order, Telemetry } from "./types";
import { ok } from "./telemetry";
import { Panel, Pill } from "./ui";

// Demo orders are SYNTHETIC files baked into the image. Only signed orders can be submitted; a draft (no approved_by)
// can only wait for a pharmacist.
const RUN: Record<string, string> = {
  "normal_ceftriaxone_iv.txt": "order-normal",
  "f1_lidocaine_iv.txt": "f1-lidocaine",
  "f2_tenfold.txt": "f2-tenfold",
};

export function Queue({ orders, t, stale, run, busy, last }: {
  orders: Order[]; t: Telemetry; stale: boolean; run: (a: string) => void; busy: boolean; last?: ActionResult;
}) {
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  return (
    <div className="stack">
      <Panel title="Cell now">
        <div className="now">
          <div><span className="k">Controller</span><Pill state={c?.state} stale={stale} /></div>
          <div><span className="k">Order in progress</span><span className="mono">{c?.order || "none"}</span></div>
          <div><span className="k">Last event</span><span className="small">{c?.last ?? "—"}</span></div>
          <button className="btn ghost" disabled={busy} onClick={() => run("prep-cell")}>Reset simulated cell</button>
        </div>
      </Panel>
      <Panel title="Order queue" right={<span className="muted small">synthetic demo orders · patient references are not real</span>}>
        <table className="tbl">
          <thead><tr><th>Order</th><th>Drug</th><th className="r">Dose</th><th>Route</th><th>Diluent</th><th className="r">Final volume</th><th>Population</th><th>Signed by</th><th /></tr></thead>
          <tbody>
            {orders.map((o) => {
              const signed = !!o.approved_by;
              const act = RUN[o.file];
              return (
                <tr key={o.file} title={o.comment}>
                  <td className="mono">{o.order_id ?? o.file}</td>
                  <td>{o.product_id ?? "—"}</td>
                  <td className="r mono">{o.dose_mg ? `${Number(o.dose_mg).toLocaleString("en-GB")} mg` : "—"}</td>
                  <td>{o.route ?? "—"}</td>
                  <td>{o.diluent_id ?? "—"}</td>
                  <td className="r mono">{o.final_volume_ul ? `${(Number(o.final_volume_ul) / 1000).toLocaleString("en-GB")} mL` : "—"}</td>
                  <td>{o.population ?? "—"}</td>
                  <td>{signed ? <span className="mono">{o.approved_by}</span> : <span className="pill hold">DRAFT: awaiting pharmacist</span>}</td>
                  <td>{act && signed ? <button className="btn" disabled={busy} onClick={() => run(act)}>Submit</button> : null}</td>
                </tr>
              );
            })}
          </tbody>
        </table>
        <p className="muted small">"Signed by" is a demo identity written in the order file. The rule engine on QNX accepts signed orders only from the operator tool (kernel-attested sender type), and accepts the AI gateway's drafts only into a pharmacist inbox.</p>
      </Panel>
      {last && <Result r={last} />}
    </div>
  );
}

export function Result({ r }: { r: ActionResult }) {
  const verdict = /verdict=(PASS|FAIL)/.exec(r.output)?.[1];
  return (
    <Panel title={`Result: ${r.label}`} right={<span className="muted small mono">exit {r.rc} · {r.ms} ms · {new Date(r.at).toLocaleTimeString()}</span>}>
      {verdict && <p>Rule engine verdict: <span className={`pill ${verdict === "PASS" ? "active" : "fault"}`}>{verdict}</span></p>}
      {r.findings.length > 0 && (
        <table className="tbl">
          <thead><tr><th>Rule</th><th>Source</th><th>Finding</th></tr></thead>
          <tbody>{r.findings.map((f, i) => <tr key={i}><td className="mono">{f.rule}</td><td className="mono small">{f.ref}</td><td>{f.msg}</td></tr>)}</tbody>
        </table>
      )}
      <details><summary className="small">Raw output from the QNX target</summary><pre className="raw">{r.output}</pre></details>
    </Panel>
  );
}
