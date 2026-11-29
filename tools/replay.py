#!/usr/bin/env python3
"""
TrueDraw replay + certificate export (host side, read-only).

Reads the controller journal (a local copy, or fetched from the target over ssh with --ssh), re-verifies the
hash chain with an INDEPENDENT implementation (this file, not core/td_journal.c), and emits:
  - replay JSON: per order, the ordered event timeline (journal records) and its outcome
  - certificate JSON (and optional HTML) for every order that reached the cross-check (ev=cert)

The journal records software intent and observations; it is not proof of what physically happened.
Usage:
  tools/replay.py --ssh [--out build/replay]          fetch from the running target
  tools/replay.py path/to/controller.jnl [--out DIR]
"""
import argparse, html, json, os, re, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from qr import qr_svg  # noqa: E402  (stdlib-only QR encoder, tools/qr.py)

DISCLAIMER = ("TrueDraw is a research prototype built for the QNX Global Hackathon. It is not a medical device, "
              "has not been clinically validated, and must not be used to prepare medication for patients.")
JPATH = "/data/var/truedraw/journal/controller.jnl"
SSH = ["ssh", "-i", os.path.expanduser("~/.ssh/truedraw_qnx"), "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
       "-o", "LogLevel=ERROR", "-p", "2222", "root@127.0.0.1"]
# Base of the read-only audit page served by tools/bridge.py (GET /audit/<certificate_id>?h=<journal record hash>).
# Local by design: the QR code points at the cell's own audit record, not at a cloud service.
AUDIT_BASE = os.environ.get("TD_AUDIT_BASE", "http://127.0.0.1:8080")
KV = re.compile(r'(\w+)=("([^"]*)"|\S+)')


def fnv(data: bytes) -> int:
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def parse(text):
    """Verify the chain; return (records, chain_ok, bad_at)."""
    recs, prev, seq_prev = [], 0, 0
    lines = text.split("\n")
    complete = text.endswith("\n")
    if lines and lines[-1] == "":
        lines.pop()
    for i, line in enumerate(lines):
        if i == len(lines) - 1 and not complete:
            return recs, False, seq_prev + 1                 # torn tail
        m = re.match(r"(\d+) ([0-9a-f]{16}) ([0-9a-f]{16}) (\d+) (.*)$", line)
        if not m:
            return recs, False, seq_prev + 1
        seq, p, h, t, body = int(m[1]), int(m[2], 16), int(m[3], 16), int(m[4]), m[5]
        if seq != seq_prev + 1 or p != prev or fnv(f"{seq} {p:016x} {t} {body}".encode()) != h:
            return recs, False, seq_prev + 1
        f = {k: (q if q is not None and v.startswith('"') else v) for k, v, q in KV.findall(body)}
        recs.append({"seq": seq, "t_ns": t, "hash": f"{h:016x}", "ev": f.get("ev"), "fields": f})
        prev, seq_prev = h, seq
    return recs, True, 0


def num(f, k):
    try:
        return int(f[k], 0)
    except (KeyError, ValueError):
        return None


def certificate(rec, end):
    f = rec["fields"]
    g = lambda k: num(f, k)
    net, dev, tol = g("ilk_net_ug"), g("deviation_ppm"), g("tolerance_ppm")
    cid = f"TD-{f.get('hash', '0x0')[2:10].upper()}-{rec['seq']:06d}"
    url = f"{AUDIT_BASE}/audit/{cid}?h={rec['hash']}"
    return {
        "certificate_id": cid,
        "status": "RESEARCH SIMULATION ARTIFACT - NOT A DISPENSING OR RELEASE DOCUMENT",
        "order_id": f.get("order"), "order_hash": f.get("hash"),
        "product": f.get("product"), "strength_mg": g("vial_mg"), "dose_mg": g("dose_mg"),
        "route": f.get("route"), "diluent": f.get("diluent"), "target_volume_ml": (g("target_ul") or 0) / 1000,
        "pharmacist_approval": f.get("approved_by") + " (demo identity)",
        "rule_engine": f.get("rules"), "drug_library_version": f.get("library"),
        "identity_check": f.get("identity") + " (interlock barcode read)",
        "kit_drug_barcode": f.get("kit_drug"), "kit_diluent_barcode": f.get("kit_diluent"),
        "independent_crosscheck": f.get("crosscheck"),
        "tare_g": (g("ilk_tare_ug") or 0) / 1e6, "gross_g": (g("ilk_gross_ug") or 0) / 1e6, "net_g": (net or 0) / 1e6,
        "density_g_per_ml": (g("density_ug_per_ul") or 0) / 1000, "density_status": f.get("density_status"),
        "estimated_volume_ml": (g("est_volume_nl") or 0) / 1e6,
        "deviation_percent": None if dev is None else dev / 1e4, "tolerance_percent": None if tol is None else tol / 1e4,
        "tolerance_basis": "engineering demonstration threshold (not a clinical acceptance criterion)",
        "uncertainty_g": (g("uncertainty_ug") or 0) / 1e6,
        "controller_deviation_percent": None if g("ctrl_deviation_ppm") is None else g("ctrl_deviation_ppm") / 1e4,
        "outcome": end["fields"].get("outcome") if end else "OPEN",
        "software_version": f.get("sw"),
        "audit_reference": {"journal_seq": rec["seq"], "journal_hash": rec["hash"], "journal": JPATH, "url": url},
        "audit_qr_svg": qr_svg(url, module_px=3, title=f"Audit record {cid}"),
        "values_origin": "simulated plant (SYNTHETIC masses); density ASSUMED",
        "disclaimer": DISCLAIMER,
    }


def build(recs, chain_ok, bad_at):
    orders, cur = {}, None
    for r in recs:
        oid = r["fields"].get("order")
        if not oid:
            continue
        o = orders.setdefault(oid, {"order_id": oid, "events": [], "outcome": "OPEN", "certificate": None})
        o["events"].append(r)
        if r["ev"] == "end":
            o["outcome"] = r["fields"].get("outcome", "?")
    # One order id can be prepared more than once (each run is its own begin ... end). A certificate belongs to ONE
    # preparation: the last `begin` before its cert record up to the first `end` after it.
    for o in orders.values():
        ev = o["events"]
        o["preparations"] = sum(1 for e in ev if e["ev"] == "begin")
        o["certificates"] = []
        for cr in (e for e in ev if e["ev"] == "cert"):
            end = next((e for e in ev if e["ev"] == "end" and e["seq"] > cr["seq"]), None)
            begin = max((e["seq"] for e in ev if e["ev"] == "begin" and e["seq"] < cr["seq"]), default=cr["seq"])
            c = certificate(cr, end)
            c["audit_reference"]["preparation_seq"] = [begin, end["seq"] if end else None]
            if o["preparations"] > 1:
                c["audit_reference"]["note"] = f"order id prepared {o['preparations']} times in this journal; this certificate covers records {begin}-{end['seq'] if end else 'open'}"
            o["certificates"].append(c)
        o["certificate"] = o["certificates"][-1] if o["certificates"] else None
    return {"journal": {"records": len(recs), "chain_ok": chain_ok, "bad_at": bad_at,
                        "verifier": "tools/replay.py (independent FNV-1a 64 implementation)",
                        "note": "tamper-evident, not tamper-proof; records software intent, not physical proof"},
            "orders": list(orders.values())}


def cert_html(c, extra=""):
    rows = "".join(f"<tr><th>{html.escape(k.replace('_', ' '))}</th><td>{html.escape(str(v))}</td></tr>"
                   for k, v in c.items() if k not in ("disclaimer", "audit_reference", "status", "audit_qr_svg"))
    a = c["audit_reference"]
    return f"""<!DOCTYPE html><html><head><meta charset="utf-8"><title>{c['certificate_id']}</title>
<style>body{{font:14px system-ui,sans-serif;max-width:760px;margin:2em auto;color:#13202b}}h1{{font-size:20px}}
.b{{border:2px solid #b42318;color:#b42318;padding:.6em;font-weight:600}}th{{text-align:left;padding:3px 12px 3px 0;color:#4a5b68;font-weight:500}}
td{{font-variant-numeric:tabular-nums}}footer{{margin-top:2em;font-size:12px;color:#4a5b68}}</style></head><body>
<p class="b">{html.escape(c['status'])}</p><h1>TrueDraw digital dose certificate {c['certificate_id']}</h1>
<table>{rows}</table><p>Audit reference: journal record {a['journal_seq']} (hash {a['journal_hash']}) in {a['journal']}</p>
<figure style="display:flex;gap:16px;align-items:center;margin:1em 0">{c['audit_qr_svg']}<figcaption>Read-only audit record (served locally by the
TrueDraw bridge; it re-verifies the journal hash chain when opened):<br><code>{html.escape(a['url'])}</code></figcaption></figure>{extra}
<footer>{html.escape(c['disclaimer'])}</footer></body></html>"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("journal", nargs="?")
    ap.add_argument("--ssh", action="store_true")
    ap.add_argument("--out")
    a = ap.parse_args()
    if a.ssh:
        text = subprocess.run(SSH + ["cat", JPATH], capture_output=True, text=True, timeout=20).stdout
    elif a.journal:
        text = open(a.journal).read()
    else:
        ap.error("give a journal file or --ssh")
    data = build(*parse(text))
    if a.out:
        os.makedirs(a.out, exist_ok=True)
        json.dump(data, open(os.path.join(a.out, "replay.json"), "w"), indent=1)
        open(os.path.join(a.out, "controller.jnl"), "w").write(text)     # the exact bytes verified, for offline re-checks
        for o in data["orders"]:
            for c in o["certificates"]:
                json.dump(c, open(os.path.join(a.out, c["certificate_id"] + ".json"), "w"), indent=1)
                open(os.path.join(a.out, c["certificate_id"] + ".html"), "w").write(cert_html(c))
    j = data["journal"]
    print(f"journal records={j['records']} chain_ok={j['chain_ok']} bad_at={j['bad_at']} orders={len(data['orders'])} "
          f"certificates={sum(len(o['certificates']) for o in data['orders'])}")
    return 0 if j["chain_ok"] else 3


if __name__ == "__main__":
    sys.exit(main())
