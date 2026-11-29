import { useEffect, useState } from "react";
import { Panel } from "./ui";

const DISCLAIMER = "TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, has not been clinically validated, and must not be used to prepare medication for patients.";

type Rec = { seq: number; t_ns: number; hash: string; ev: string; fields: Record<string, string> };
type Cert = Record<string, unknown> & { certificate_id: string; status: string; audit_reference: Record<string, unknown> };
type OrderRep = { order_id: string; events: Rec[]; outcome: string; certificate: Cert | null };
type Replay = { journal: { records: number; chain_ok: boolean; bad_at: number; verifier: string; note: string }; orders: OrderRep[] };

export function Audit() {
  const [r, setR] = useState<Replay | null>(null);
  const [err, setErr] = useState<string>();
  const [sel, setSel] = useState<string>();
  const load = () => fetch("/api/replay").then((x) => x.json()).then((j) => { if (j.error) setErr(j.error); else { setR(j); setErr(undefined); } }).catch((e) => setErr(String(e)));
  useEffect(() => { load(); }, []);
  const o = r?.orders.find((x) => x.order_id === sel) ?? r?.orders[r.orders.length - 1];
  return (
    <div className="grid audit">
      <div className="stack">
        <Panel title="Journal" right={<button className="btn ghost" onClick={load}>Re-verify</button>}>
          {err && <p className="pill fault">{err}</p>}
          {r && (
            <>
              <p>{r.journal.chain_ok ? <span className="pill active">HASH CHAIN VERIFIED</span> : <span className="pill fault">CHAIN BROKEN at record {r.journal.bad_at}</span>} <span className="mono small">{r.journal.records} records</span></p>
              <p className="muted small">{r.journal.verifier}. {r.journal.note}.</p>
            </>
          )}
        </Panel>
        <Panel title="Orders">
          <table className="tbl sel">
            <thead><tr><th>Order</th><th>Outcome</th><th className="r">Events</th></tr></thead>
            <tbody>{(r?.orders ?? []).slice().reverse().map((x) => (
              <tr key={x.order_id} className={x.order_id === o?.order_id ? "on" : ""} onClick={() => setSel(x.order_id)}>
                <td className="mono">{x.order_id}</td>
                <td><span className={`pill ${x.outcome === "RELEASED" ? "active" : x.outcome === "QUARANTINED" ? "hold" : "neutral"}`}>{x.outcome}</span></td>
                <td className="r mono">{x.events.length}</td></tr>))}
            </tbody>
          </table>
        </Panel>
      </div>
      <div className="stack">
        {o?.certificate && <Certificate c={o.certificate} />}
        {o && (
          <Panel title={`Replay: ${o.order_id}`} right={<span className="muted small">what the system recorded, in order (not a way to resume)</span>}>
            <ol className="timeline">
              {o.events.map((e) => (
                <li key={e.seq}>
                  <span className="mono small seq">#{e.seq}</span>
                  <span className="mono small">{(e.t_ns / 1e9).toFixed(3)} s</span>
                  <b>{e.ev}</b>
                  <span className="small">{summary(e)}</span>
                </li>
              ))}
            </ol>
          </Panel>
        )}
      </div>
    </div>
  );
}

function summary(e: Rec): string {
  const f = e.fields;
  if (e.ev === "state") return `${f.from ?? ""} → ${f.to ?? ""} ${f.reason ? `(${f.reason})` : ""}`;
  if (e.ev === "cert") return `cross-check ${f.crosscheck ?? "?"}, deviation ${f.deviation_ppm ? (Number(f.deviation_ppm) / 1e4).toFixed(3) + " %" : "?"}`;
  return Object.entries(f).filter(([k]) => !["ev", "order"].includes(k)).slice(0, 4).map(([k, v]) => `${k}=${v}`).join(" ");
}

function Certificate({ c }: { c: Cert }) {
  const skip = new Set(["disclaimer", "audit_reference", "status", "certificate_id", "audit_qr_svg"]);
  const qr = typeof c.audit_qr_svg === "string" ? c.audit_qr_svg : "";
  const a = c.audit_reference;
  return (
    <section className="panel cert">
      <p className="cert-banner">{c.status}</p>
      <header><h2>Digital dose certificate <span className="mono">{c.certificate_id}</span></h2><button className="btn ghost" onClick={() => window.print()}>Print</button></header>
      <table className="tbl kv"><tbody>
        {Object.entries(c).filter(([k]) => !skip.has(k)).map(([k, v]) => <tr key={k}><th>{k.replace(/_/g, " ")}</th><td className="mono">{String(v)}</td></tr>)}
      </tbody></table>
      <p className="small">Audit reference: journal record {String(a.journal_seq)} (hash <span className="mono">{String(a.journal_hash)}</span>)</p>
      {qr && (
        <figure className="cert-qr">
          {/* SVG from tools/qr.py, shown as an image (an <img> SVG cannot run scripts) */}
          <img src={"data:image/svg+xml;charset=utf-8," + encodeURIComponent(qr)} alt={"QR code: audit record " + c.certificate_id} />
          <figcaption>Scan for the read-only audit record. The bridge re-verifies the journal hash chain when it is opened.<br />
            <a className="mono" href={String(a.url)} target="_blank" rel="noreferrer">{String(a.url)}</a></figcaption>
        </figure>
      )}
      <p className="cert-disc">{DISCLAIMER}</p>
    </section>
  );
}
