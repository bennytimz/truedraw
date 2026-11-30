import type { ActionResult, Order, Telemetry } from "./types";
import { ok } from "./telemetry";
import { Section, State } from "./ui";
import { DrugName } from "./domain";

// Demo orders are SYNTHETIC files baked into the image. Only signed orders can be submitted; a draft (no approved_by)
// can only wait for a pharmacist.
const RUN: Record<string, string> = {
  "normal_ceftriaxone_iv.txt": "order-normal",
  "f1_lidocaine_iv.txt": "f1-lidocaine",
  "f2_tenfold.txt": "f2-tenfold",
  "neonate_calcium_iv.txt": "order-neonate",
};

export function Queue({ orders, t, stale, run, busy, last }: {
  orders: Order[]; t: Telemetry; stale: boolean; run: (a: string) => void; busy: boolean; last?: ActionResult;
}) {
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  return (
    <div className="page">
      <div className="now-strip">
        <div><span className="lbl">Cell</span><State s={c?.state} kind="ctrl" stale={stale} /></div>
        <div><span className="lbl">Order in progress</span><span>{c?.order || "None"}</span></div>
        <button className="btn quiet" disabled={busy} onClick={() => run("prep-cell")}>Reset simulated cell</button>
      </div>
      <Section title="Orders" aside={<span className="small muted">Synthetic demo orders. Patient references are not real.</span>}>
        <ul className="orders">
          {orders.length === 0 && <li className="muted">No orders: the bridge is not connected.</li>}
          {orders.map((o) => {
            const signed = !!o.approved_by;
            const act = RUN[o.file];
            const inCell = !!o.order_id && o.order_id === c?.order;
            return (
              <li key={o.file} className={`order ${inCell ? "in-cell" : ""}`} title={o.comment}>
                <div className="o-main">
                  <span className="o-id">{o.order_id ?? o.file}</span>
                  <span className="o-drug"><DrugName id={o.product_id} strength={false} /> <span>{o.dose_mg ? Number(o.dose_mg).toLocaleString("en-GB") : "–"}</span> mg {o.route ?? ""}</span>
                  <span className="o-sub">in <DrugName id={o.diluent_id} /> to <span>{o.final_volume_ul ? (Number(o.final_volume_ul) / 1000).toLocaleString("en-GB") : "–"}</span> mL, {o.population ?? "population not given"}</span>
                </div>
                <div className="o-state">
                  {inCell ? <span className="o-flag">In the cell</span> : signed ? <span>Signed by {o.approved_by}</span> : <span className="o-flag draft">Draft: awaiting pharmacist</span>}
                </div>
                <div className="o-act">{act && signed ? <button className="btn" disabled={busy} onClick={() => run(act)}>Submit</button> : null}</div>
              </li>
            );
          })}
        </ul>
        <p className="small muted note">“Signed by” is a demo identity written in the order file. The rule engine on QNX accepts signed orders only from the operator tool (kernel-attested sender type). It accepts the AI gateway's drafts only into a pharmacist inbox.</p>
      </Section>
      {last && <Result r={last} />}
    </div>
  );
}

export function Result({ r }: { r: ActionResult }) {
  const verdict = /verdict=(PASS|FAIL)/.exec(r.output)?.[1];
  return (
    <Section title={r.label} className="result" aside={<span className="small muted">Exit {r.rc}, {r.ms} ms, {new Date(r.at).toLocaleTimeString()}</span>}>
      {verdict && <p className="verdict">Rule engine verdict: <b className={verdict === "PASS" ? "pass-t" : "fail-t"}>{verdict === "PASS" ? "Pass" : "Fail"}</b></p>}
      {r.findings.length > 0 && (
        <ul className="findings">{r.findings.map((f, i) => <li key={i}><span className="rule-id">{f.rule}</span><span>{f.msg}</span><span className="small muted">{f.ref}</span></li>)}</ul>
      )}
      <details><summary className="small">Raw output from the QNX target</summary><pre className="raw">{r.output}</pre></details>
    </Section>
  );
}
