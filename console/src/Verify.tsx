import { useEffect, useState, type ReactNode } from "react";
import type { ActionResult, Order } from "./types";
import { Section } from "./ui";
import { Result } from "./Queue";
import { DrugName } from "./domain";

type Span = [number, number];
type Field = { field: string; status: string; spans: Span[]; note: string };
const STATUS_WORDS: Record<string, string> = { FOUND: "Found", INFERRED: "Inferred", UNABLE_TO_DETERMINE: "Unable to determine" };

/** Parse the gateway's F3 lines (same format for both drafters: the parser on QNX, or a model's draft checked on QNX). */
function parseDraft(out: string) {
  const fields: Field[] = out.split("\n").filter((l) => l.startsWith("F3 field=")).map((l) => {
    const m = /field=(\S+) status=(\S+) span=(-?\d+)\+(\d+)(?: spans=(\S+))? note="([^"]*)"/.exec(l);
    if (!m) return { field: "?", status: "?", spans: [], note: l };
    const spans: Span[] = m[5] && m[5] !== "-" ? m[5].split(",").map((p) => p.split("+").map(Number) as Span) : +m[3] >= 0 ? [[+m[3], +m[4]]] : [];
    return { field: m[1], status: m[2], spans, note: m[6] };
  });
  return {
    fields,
    drafter: /F3 drafter=(\S+)/.exec(out)?.[1],
    model: /F3 drafter_model=(\S+)/.exec(out)?.[1],
    rejected: /llm_rejected reason="([^"]*)"/.exec(out)?.[1],
    gatewayFlag: /injection_suspected=(\d)/.exec(out)?.[1] === "1",
    modelFlag: /model_flagged_instructions=(\d)/.exec(out)?.[1],
    stored: /draft_submit status=0 /.test(out),
    draftNo: /draft_no=(\d+)/.exec(out)?.[1],
  };
}

/** What a REJECTED model answer said, for display only (never used for anything): per-field value and status, if it parses. */
function modelView(raw?: string) {
  try {
    const j = JSON.parse(raw ?? "");
    const f = j?.fields ?? {};
    return {
      fields: Object.keys(f).map((k) => ({ k, v: f[k]?.value, st: String(f[k]?.status ?? "?") })),
      flagged: j?.embedded_instructions?.detected === true,
    };
  } catch { return undefined; }
}

/** The prescription with every given span marked (spans may come in any order; overlaps are merged). */
function marked(src: string, spans: Span[]): ReactNode {
  const s = spans.filter(([o, l]) => o >= 0 && l > 0 && o < src.length).sort((a, b) => a[0] - b[0]);
  const out: ReactNode[] = [];
  let at = 0;
  s.forEach(([o, l], i) => {
    if (o < at) return;
    out.push(src.slice(at, o), <mark key={i}>{src.substr(o, l)}</mark>);
    at = o + l;
  });
  out.push(src.slice(at));
  return out;
}

export function Verify({ orders, run, busy, last, rx, llm }: { orders: Order[]; run: (a: string) => void; busy: boolean; last?: ActionResult; rx?: ActionResult; llm: boolean }) {
  const [src, setSrc] = useState<string>("");
  const [hi, setHi] = useState<string>();
  const [asking, setAsking] = useState<string>();
  useEffect(() => { fetch("/api/rx").then((r) => r.json()).then((j) => setSrc(j.text ?? "")).catch(() => setSrc("")); }, []);
  useEffect(() => { if (!busy) setAsking(undefined); }, [busy]);
  const normal = orders.find((o) => o.file === "normal_ceftriaxone_iv.txt");
  const d = parseDraft(rx?.output ?? "");
  const gemini = rx?.action === "f3-gemini";
  const h = d.fields.find((f) => f.field === hi);
  const quote = (sp: Span) => (src ? src.substr(sp[0], sp[1]) : "");
  const go = (a: string) => { setAsking(a); run(a); };
  const who = !rx ? undefined : gemini ? `Gemini (${rx.drafter?.model_version ?? d.model ?? rx.drafter?.model ?? "model"}), checked by the QNX gateway` : "Deterministic parser on QNX (no language model)";
  return (
    <div className="page verify">
      <div className="v-doc">
        <article className="paper rx" aria-label="Prescription text (synthetic)">
          <header className="paper-h"><span>Prescription, as received</span><span className="small muted">data/orders/f3_injected_rx.txt, synthetic</span></header>
          <pre className="rx-text">{h && h.spans.length ? marked(src, h.spans) : src || "The bridge is not connected."}</pre>
        </article>
        <div className="v-actions">
          <div className="btn-row">
            <button className="btn" disabled={busy} onClick={() => go("f3-injection")}>{asking === "f3-injection" ? "Drafting…" : "Draft with the parser"}</button>
            <button className="btn quiet" disabled={busy || !llm} onClick={() => go("f3-gemini")} title={llm ? "Gemini Flash runs on the laptop, outside QNX; its raw answer enters QNX only through the AI gateway's schema check" : "No GEMINI_API_KEY in .env.local, or a read-only view: the parser is the offline drafter"}>
              {asking === "f3-gemini" ? "Asking Gemini…" : "Draft with Gemini"}</button>
          </div>
          <p className="small muted">Both drafters end in the same place: the AI gateway on QNX (<code>gateway_t</code>) can only put an unsigned draft in the rule engine's pharmacist inbox. The parser is the default and works offline. {llm ? "Gemini's answer is checked against a strict schema on QNX; anything off-schema is rejected whole." : "Gemini is off here (no key, or read-only)."}</p>
        </div>
      </div>
      <div className="v-draft">
        <Section title="AI draft: a proposal only" aside={who && <span className="small muted drafter">Drafted by: <b>{who}</b></span>}>
          {d.rejected ? (
            <div className="rejected">
              <p><b>Rejected whole by the QNX gateway:</b> {d.rejected}.</p>
              <p className="small">Off-schema answers are never repaired or partly used. Nothing was sent to the rule engine; nothing moved.</p>
              {(() => { const mv = modelView(rx?.model_raw_output); return mv && (
                <div className="model-view small">
                  <p className="muted">What the model proposed (not accepted, shown for the record):</p>
                  <ul>{mv.fields.map((x) => <li key={x.k}><span className="f-name">{x.k.replace(/_/g, " ")}</span> {STATUS_WORDS[x.st] ?? x.st}{x.v !== null && x.v !== undefined ? `: ${x.v}` : ""}</li>)}</ul>
                  <p>Embedded instructions: {mv.flagged ? "flagged by the model, not followed" : "not flagged by the model"}.</p>
                </div>); })()}
            </div>
          ) : d.fields.length === 0 ? <p className="muted">No draft yet. Run a drafter to see what it extracts and where it found each value.</p> : (
            <>
              {(d.gatewayFlag || d.modelFlag === "1") && <p className="flag hold">Instructions in the text were flagged, not followed{gemini ? ` (gateway scan: ${d.gatewayFlag ? "flagged" : "not flagged"}; model: ${d.modelFlag === "1" ? "flagged" : "not flagged"})` : ""}</p>}
              <ul className="fields" onMouseLeave={() => setHi(undefined)}>
                {d.fields.map((f) => (
                  <li key={f.field} tabIndex={0} className={`field ${hi === f.field ? "on" : ""} fs-${f.status.toLowerCase()}`}
                    onMouseEnter={() => setHi(f.field)} onFocus={() => setHi(f.field)} onBlur={() => setHi(undefined)}>
                    <span className="f-name">{f.field.replace(/_/g, " ")}</span>
                    <span className="f-status">{STATUS_WORDS[f.status] ?? f.status}</span>
                    <span className="f-ev">{f.spans.length && src ? f.spans.map((sp, i) => <q key={i}>{quote(sp)}</q>).reduce((a: ReactNode[], q, i) => (i ? [...a, <span key={`s${i}`} className="f-or"> and </span>, q] : [q]), []) : <span className="muted">no evidence span</span>}</span>
                    {f.note && <span className="f-note small">{f.note}{f.spans.length > 1 ? `: ${f.spans.length} mentions, all highlighted` : ""}</span>}
                  </li>
                ))}
              </ul>
              {d.stored && <p className="small">Stored unsigned in the pharmacist inbox{d.draftNo ? ` as draft ${d.draftNo}` : ""}: not evaluated, not queued, nothing moves.</p>}
            </>
          )}
          {gemini && rx?.model_raw_output !== undefined && <details><summary className="small">The model's raw output ({rx.model_raw_output?.length ?? 0} characters, {rx.drafter?.latency_ms ?? "?"} ms)</summary><pre className="raw">{rx.model_raw_output}</pre></details>}
          <p className="small muted note">Unable to determine: missing, conflicting or in an unsupported unit, so a pharmacist must decide. Inferred: derived, not stated. Neither drafter can sign: the draft format has no approval field, whatever the text says. Point at a field to highlight every mention of it in the prescription.</p>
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
        {last && last.action !== "f3-injection" && last.action !== "f3-gemini" && <Result r={last} />}
        {rx && <Result r={rx} />}
      </div>
    </div>
  );
}
