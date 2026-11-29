import { useEffect, useState } from "react";
import type { ActionResult, Order } from "./types";
import { Section } from "./ui";
import { Result } from "./Queue";
import { DrugName } from "./domain";

type Field = { field: string; status: string; off: number; len: number; note: string };
const STATUS_WORDS: Record<string, string> = { FOUND: "Found", INFERRED: "Inferred", UNABLE_TO_DETERMINE: "Unable to determine" };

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
    <div className="page verify">
      <div className="v-doc">
        <article className="paper rx" aria-label="Prescription text (synthetic)">
          <header className="paper-h"><span>Prescription, as received</span><span className="small muted">data/orders/f3_injected_rx.txt, synthetic</span></header>
          <pre className="rx-text">
            {h && h.off >= 0 ? <>{src.slice(0, h.off)}<mark>{src.substr(h.off, h.len)}</mark>{src.slice(h.off + h.len)}</> : src || "The bridge is not connected."}
          </pre>
        </article>
        <div className="v-actions">
          <button className="btn" disabled={busy} onClick={() => run("f3-injection")}>Draft with the AI gateway</button>
          <p className="small muted">The gateway runs on QNX as <code>gateway_t</code>. It can only place an unsigned draft in the rule engine's pharmacist inbox. Here it uses the deterministic offline parser; no language model is involved.</p>
        </div>
      </div>
      <div className="v-draft">
        <Section title="AI draft: a proposal only" aside={inj?.[1] === "1" ? <span className="flag hold">Instructions in the text were flagged, not followed</span> : null}>
          {fields.length === 0 ? <p className="muted">No draft yet. Run the gateway to see what it extracts and where it found each value.</p> : (
            <ul className="fields" onMouseLeave={() => setHi(undefined)}>
              {fields.map((f) => (
                <li key={f.field} tabIndex={0} className={`field ${hi === f.field ? "on" : ""} fs-${f.status.toLowerCase()}`}
                  onMouseEnter={() => setHi(f.field)} onFocus={() => setHi(f.field)} onBlur={() => setHi(undefined)}>
                  <span className="f-name">{f.field.replace(/_/g, " ")}</span>
                  <span className="f-status">{STATUS_WORDS[f.status] ?? f.status}</span>
                  <span className="f-ev">{quote(f) ? <q>{quote(f)}</q> : <span className="muted">no evidence span</span>}</span>
                  {f.note && <span className="f-note small">{f.note}</span>}
                </li>
              ))}
            </ul>
          )}
          <p className="small muted note">Unable to determine: missing, conflicting or in an unsupported unit, so a pharmacist must decide. Inferred: derived, not stated. The parser never chooses between conflicting values and never signs, whatever the text says. Point at a field to highlight its first mention in the prescription.</p>
        </Section>
        <Section title="Signed order on file" aside={<span className="small muted">Demo identity</span>}>
          {normal ? (
            <dl className="order-kv">
              <dt>Order</dt><dd>{normal.order_id}</dd>
              <dt>Patient</dt><dd>{normal.patient_ref} ({normal.population})</dd>
              <dt>Drug</dt><dd><DrugName id={normal.product_id} strength={false} /> <span>{Number(normal.dose_mg).toLocaleString("en-GB")}</span> mg {normal.route}</dd>
              <dt>Diluent</dt><dd><DrugName id={normal.diluent_id} /> to <span>{Number(normal.final_volume_ul) / 1000}</span> mL</dd>
              <dt>Signed by</dt><dd>{normal.approved_by}</dd>
            </dl>
          ) : <p className="muted">The bridge is not connected.</p>}
          <button className="btn" disabled={busy || !normal} onClick={() => run("order-normal")}>Submit to the deterministic rules</button>
        </Section>
        {last && last.action !== "f3-injection" && <Result r={last} />}
        {rx && <Result r={rx} />}
      </div>
    </div>
  );
}
