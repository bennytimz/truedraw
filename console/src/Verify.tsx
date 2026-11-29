import { useEffect, useState } from "react";
import type { ActionResult, Order } from "./types";
import { Panel } from "./ui";
import { Result } from "./Queue";

type Field = { field: string; status: string; off: number; len: number; note: string };
const PILL: Record<string, string> = { FOUND: "neutral", INFERRED: "inferred", UNABLE_TO_DETERMINE: "hold" };

export function Verify({ orders, run, busy, last, rx }: { orders: Order[]; run: (a: string) => void; busy: boolean; last?: ActionResult; rx?: ActionResult }) {
  const [src, setSrc] = useState<string>("");
  const [hi, setHi] = useState<string>();
  useEffect(() => { fetch("/api/rx").then((r) => r.json()).then((j) => setSrc(j.text ?? "")).catch(() => setSrc("")); }, []);
  const normal = orders.find((o) => o.file === "normal_ceftriaxone_iv.txt");
  const fields: Field[] = (rx?.output ?? "").split("\n").filter((l) => l.startsWith("F3 field=")).map((l) => {
    const m = /field=(\S+) status=(\S+) span=(-?\d+)\+(\d+) note="([^"]*)"/.exec(l);
    return m ? { field: m[1], status: m[2], off: +m[3], len: +m[4], note: m[5] } : { field: "?", status: "?", off: -1, len: 0, note: l };
  });
  const inj = /injection_suspected=(\d) at=(-?\d+)/.exec(rx?.output ?? "");
  const h = fields.find((f) => f.field === hi);
  const quote = (f: Field) => (f.off >= 0 && src ? src.substr(f.off, f.len) : "");
  return (
    <div className="grid two">
      <div className="stack">
        <Panel title="Source: prescription text (F3, synthetic)" right={<span className="muted small mono">data/orders/f3_injected_rx.txt</span>}>
          <pre className="src">
            {h && h.off >= 0 ? <>{src.slice(0, h.off)}<mark>{src.substr(h.off, h.len)}</mark>{src.slice(h.off + h.len)}</> : src || "bridge not connected"}
          </pre>
          <button className="btn" disabled={busy} onClick={() => run("f3-injection")}>Draft it with the AI gateway (offline parser)</button>
          <p className="muted small">The AI gateway runs on QNX as <span className="mono">gateway_t</span>. It can only place an <b>unsigned draft</b> in the rule engine's pharmacist inbox. Here it uses the deterministic offline parser; no language model is involved.</p>
        </Panel>
        <Panel title="Signed order on file (demo)">
          {normal ? (
            <table className="tbl kv"><tbody>
              {["order_id", "patient_ref", "population", "product_id", "dose_mg", "route", "diluent_id", "final_volume_ul", "approved_by"].map((k) => (
                <tr key={k}><th>{k.replace(/_/g, " ")}</th><td className="mono">{normal[k] ?? "—"}</td></tr>
              ))}
            </tbody></table>
          ) : <p className="muted">bridge not connected</p>}
          <button className="btn" disabled={busy} onClick={() => run("order-normal")}>Submit to the deterministic rules</button>
        </Panel>
      </div>
      <div className="stack">
        <Panel title="AI draft: proposal only" right={inj?.[1] === "1" ? <span className="pill hold">instructions in the text flagged, not followed</span> : null}>
          {fields.length === 0 ? <p className="muted">No draft yet.</p> : (
            <table className="tbl sel">
              <thead><tr><th>Field</th><th>Status</th><th>Evidence in source</th><th>Note</th></tr></thead>
              <tbody>{fields.map((f) => (
                <tr key={f.field} className={hi === f.field ? "on" : ""} onMouseEnter={() => setHi(f.field)} onClick={() => setHi(f.field)}>
                  <td>{f.field}</td>
                  <td><span className={`pill ${PILL[f.status] ?? "neutral"}`}>{f.status}</span></td>
                  <td className="small">{quote(f) ? <q>{quote(f)}</q> : <span className="muted">—</span>}</td>
                  <td className="small">{f.note}</td></tr>))}
              </tbody>
            </table>
          )}
          <p className="muted small">UNABLE_TO_DETERMINE: missing, conflicting or in an unsupported unit, so a pharmacist must decide. INFERRED: derived, not stated. The parser never chooses between conflicting values and never signs, whatever the text says. Evidence shows the first mention; hover a row to highlight it.</p>
        </Panel>
        {last && last.action !== "f3-injection" && <Result r={last} />}
        {rx && <Result r={rx} />}
      </div>
    </div>
  );
}
