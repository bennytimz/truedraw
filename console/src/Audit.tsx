import { useEffect, useState } from "react";
import { Section } from "./ui";
import { DrugName, DISCLAIMER } from "./domain";
import { SyringeRule } from "./SyringeRule";

type Rec = { seq: number; t_ns: number; hash: string; ev: string; fields: Record<string, string> };
type Cert = Record<string, unknown> & {
  certificate_id: string; status: string; outcome: string; order_id: string;
  audit_reference: { journal_seq: number; journal_hash: string; url: string; preparation_seq: [number, number | null]; note?: string };
};
type OrderRep = { order_id: string; events: Rec[]; outcome: string; certificates: Cert[]; preparations: number };
type Replay = { journal: { records: number; chain_ok: boolean; bad_at: number; verifier: string; note: string }; orders: OrderRep[] };

/** One preparation = one begin..end run of an order. A certificate covers exactly one preparation; an order that was
 *  blocked before any preparation has no certificate and is listed with its own records. */
type Item = { key: string; order: OrderRep; cert?: Cert; events: Rec[]; outcome: string };
function items(r: Replay): Item[] {
  const out: Item[] = [];
  for (const o of r.orders) {
    if (o.certificates.length) for (const c of o.certificates) {
      const [lo, hi] = c.audit_reference.preparation_seq;
      out.push({ key: c.certificate_id, order: o, cert: c, outcome: c.outcome, events: o.events.filter((e) => e.seq >= lo && (hi === null || e.seq <= hi)) });
    }
    else out.push({ key: `${o.order_id}#${o.events[0]?.seq ?? 0}`, order: o, events: o.events, outcome: o.outcome });
  }
  return out.sort((a, b) => (b.events[0]?.seq ?? 0) - (a.events[0]?.seq ?? 0));
}
const OUTCOME: Record<string, string> = { RELEASED: "Released", QUARANTINED: "Quarantined", OPEN: "Open", REJECTED: "Rejected" };
const outcomeWords = (s?: string) => (s ? OUTCOME[s] ?? s.charAt(0) + s.slice(1).toLowerCase().replace(/_/g, " ") : "–");

export function Audit() {
  const [r, setR] = useState<Replay | null>(null);
  const [err, setErr] = useState<string>();
  const [sel, setSel] = useState<string>();
  const load = () => fetch("/api/replay").then((x) => x.json()).then((j) => { if (j.error) setErr(j.error); else { setR(j); setErr(undefined); } }).catch((e) => setErr(String(e)));
  useEffect(() => { load(); }, []);
  const list = r ? items(r) : [];
  const it = list.find((x) => x.key === sel) ?? list.find((x) => x.cert) ?? list[0];
  return (
    <div className="page audit-layout">
      <aside className="audit-side">
        <Section title="Journal" aside={<button className="btn quiet" onClick={load}>Re-verify</button>}>
          {err && <p className="fail-t">{err}</p>}
          {r && <>
            <p className={r.journal.chain_ok ? "chain ok" : "chain bad"}>{r.journal.chain_ok ? "Hash chain verified" : `Hash chain broken at record ${r.journal.bad_at}`}, <span className="num">{r.journal.records}</span> records</p>
            <p className="small muted">{r.journal.verifier}. The journal is {r.journal.note}.</p>
          </>}
        </Section>
        <details className="preps-d" open={!matchMedia("(max-width: 700px)").matches}>
          <summary><span className="preps-h">Preparations</span> <span className="small muted">{list.length} in the journal{it ? `, showing ${it.order.order_id}` : ""}</span></summary>
          <ul className="preps">
            {list.map((x) => (
              <li key={x.key}><button className={`prep ${x === it ? "on" : ""}`} aria-current={x === it ? "true" : undefined} onClick={() => setSel(x.key)}>
                <span className="prep-id">{x.order.order_id}</span>
                <span className="prep-sub">{x.cert ? x.cert.certificate_id : "No certificate"}</span>
                <span className={`prep-out o-${(x.outcome || "").toLowerCase()}`}>{outcomeWords(x.outcome)}</span>
              </button></li>
            ))}
            {r && list.length === 0 && <li className="muted">No orders in the journal yet.</li>}
          </ul>
        </details>
      </aside>
      <div className="audit-main">
        {it?.cert ? <Certificate c={it.cert} /> : it && <p className="paper empty-cert">Order {it.order.order_id} has no certificate: it never completed a weighed preparation ({outcomeWords(it.outcome).toLowerCase()}). Its journal records are below.</p>}
        {it && (
          <Section title={it.cert ? "Preparation record" : "Order record"} aside={<span className="small muted">Records {it.events[0]?.seq ?? "–"}–{it.events[it.events.length - 1]?.seq ?? "–"} of the journal. What the system recorded, in order; not a way to resume.</span>}>
            <ol className="timeline">
              {it.events.map((e) => (
                <li key={e.seq} className={`ev ev-${e.ev}`}>
                  <span className="ev-seq num">{e.seq}</span>
                  <span className="ev-t num">{(e.t_ns / 1e9).toFixed(3)} s</span>
                  <span className="ev-name">{e.ev}</span>
                  <span className="ev-sum">{summary(e)}</span>
                </li>
              ))}
            </ol>
          </Section>
        )}
      </div>
    </div>
  );
}

function summary(e: Rec): string {
  const f = e.fields;
  if (e.ev === "state") return `${f.from ?? ""} → ${f.to ?? ""}${f.reason ? `: ${f.reason}` : ""}`;
  if (e.ev === "cert") return `cross-check ${f.crosscheck ?? "?"}, deviation ${f.deviation_ppm ? (Number(f.deviation_ppm) / 1e4).toFixed(3) + " %" : "?"}`;
  return Object.entries(f).filter(([k]) => !["ev", "order"].includes(k)).slice(0, 4).map(([k, v]) => `${k} ${v}`).join(", ");
}

const g = (c: Cert, k: string) => c[k] as number | string | null | undefined;
const fmt = (v: unknown, d: number) => (typeof v === "number" ? v.toFixed(d) : "–");

/** Designed like a pharmacy compounding label (top) and worksheet (below). Every value comes from the journal's cert
 *  record via tools/replay.py; masses are SYNTHETIC (simulated plant), density ASSUMED. */
export function Certificate({ c }: { c: Cert }) {
  const qr = typeof c.audit_qr_svg === "string" ? c.audit_qr_svg : "";
  const a = c.audit_reference;
  const sw = String(g(c, "software_version") ?? "");
  const dirty = /dirty/.test(sw);
  const dev = g(c, "deviation_percent") as number | null, tol = g(c, "tolerance_percent") as number | null;
  return (
    <article className="certificate">
      <p className="cert-status" role="note">Research simulation artifact. Not a dispensing or release document.</p>
      {dirty && <p className="cert-dirty">Built from a working tree with uncommitted changes ({sw}). Rebuild with make demo-image for evidence.</p>}
      <div className="label">
        <div className="label-body">
          <p className="label-kind">Compounded preparation, simulated</p>
          <p className="label-drug"><DrugName id={String(g(c, "product"))} strength={false} /> {String(g(c, "dose_mg") ?? "–")} mg</p>
          <p className="label-line">in <DrugName id={String(g(c, "diluent"))} />, {fmt(g(c, "target_volume_ml"), 0)} mL, {String(g(c, "route") ?? "")}</p>
          <dl className="label-kv">
            <dt>Order</dt><dd>{c.order_id}</dd>
            <dt>Certificate</dt><dd>{c.certificate_id}</dd>
            <dt>Outcome</dt><dd className={`o-${String(c.outcome).toLowerCase()}`}>{outcomeWords(c.outcome)}</dd>
            <dt>Checked by</dt><dd>{String(g(c, "pharmacist_approval") ?? "–")}</dd>
          </dl>
        </div>
        {qr && <figure className="label-qr">
          {/* SVG from tools/qr.py, shown as an image (an <img> SVG cannot run scripts) */}
          <img src={"data:image/svg+xml;charset=utf-8," + encodeURIComponent(qr)} alt={"QR code linking to the read-only audit record " + c.certificate_id} />
          <figcaption>Audit record</figcaption>
        </figure>}
      </div>

      <div className="worksheet">
        <section className="ws-sec">
          <h3>Gravimetric check</h3>
          <SyringeRule ul={typeof g(c, "estimated_volume_ml") === "number" ? (g(c, "estimated_volume_ml") as number) * 1000 : undefined} targetUl={(g(c, "target_volume_ml") as number) * 1000} fluid="ceftriaxone" stale={false} label="Estimated volume" />
          <dl className="ws-kv">
            <dt>Tare</dt><dd><span className="num">{fmt(g(c, "tare_g"), 3)}</span> g</dd>
            <dt>Gross</dt><dd><span className="num">{fmt(g(c, "gross_g"), 3)}</span> g</dd>
            <dt>Net</dt><dd><span className="num">{fmt(g(c, "net_g"), 3)}</span> g <span className="muted">± {fmt(g(c, "uncertainty_g"), 3)} g</span></dd>
            <dt>Density</dt><dd><span className="num">{fmt(g(c, "density_g_per_ml"), 3)}</span> g/mL <span className="muted">{String(g(c, "density_status") ?? "")}</span></dd>
            <dt>Estimated volume</dt><dd><span className="num">{fmt(g(c, "estimated_volume_ml"), 2)}</span> mL <span className="muted">net ÷ density</span></dd>
            <dt>Deviation</dt><dd><span className="num">{fmt(dev, 3)}</span> % <span className="muted">limit ± {fmt(tol, 0)} %, {String(g(c, "tolerance_basis") ?? "")}</span></dd>
            <dt>Controller's own figure</dt><dd><span className="num">{fmt(g(c, "controller_deviation_percent"), 3)}</span> %</dd>
            <dt>Independent cross-check</dt><dd>{String(g(c, "independent_crosscheck") ?? "–")}</dd>
          </dl>
          <p className="small muted">{String(g(c, "values_origin") ?? "")}</p>
        </section>
        <section className="ws-sec">
          <h3>Identity and rules</h3>
          <dl className="ws-kv">
            <dt>Rule engine</dt><dd>{String(g(c, "rule_engine") ?? "–")}</dd>
            <dt>Drug library</dt><dd>{String(g(c, "drug_library_version") ?? "–")}</dd>
            <dt>Kit identity</dt><dd>{String(g(c, "identity_check") ?? "–")}</dd>
            <dt>Drug vial</dt><dd className="bc">{String(g(c, "kit_drug_barcode") ?? "–")}</dd>
            <dt>Diluent</dt><dd className="bc">{String(g(c, "kit_diluent_barcode") ?? "–")}</dd>
            <dt>Strength</dt><dd>{String(g(c, "strength_mg") ?? "–")} mg per vial</dd>
          </dl>
        </section>
        <section className="ws-sec">
          <h3>Audit</h3>
          <dl className="ws-kv">
            <dt>Software</dt><dd className={dirty ? "fail-t" : ""}>{sw || "–"}</dd>
            <dt>Journal record</dt><dd><span className="num">{a.journal_seq}</span>, hash <span className="bc">{a.journal_hash}</span></dd>
            <dt>This preparation</dt><dd>records <span className="num">{a.preparation_seq[0]}–{a.preparation_seq[1] ?? "open"}</span>{a.note ? <span className="muted">. {a.note}</span> : null}</dd>
            <dt>Audit page</dt><dd><a href={a.url} target="_blank" rel="noreferrer" className="bc">{a.url}</a></dd>
          </dl>
          <p className="small muted">The audit page is served by the bridge on the local network. It re-verifies the journal hash chain each time it is opened.</p>
        </section>
      </div>
      <div className="cert-foot">
        <p className="disclaimer">{DISCLAIMER}</p>
        <button className="btn quiet" onClick={() => window.print()}>Print</button>
      </div>
    </article>
  );
}
