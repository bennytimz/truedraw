#!/usr/bin/env python3
"""
TrueDraw telemetry bridge (host side, Zone C). Python standard library only.

  tools/bridge.py [--port 8080] [--static console/dist]

- Telemetry: runs `td_telemetry -s` on the QNX target over ssh, as security type td_telemetry_t (READ-ONLY: it can query
  status but is refused every command; tests TEL-01..06), and relays each JSON line to browsers as Server-Sent Events
  (GET /api/stream). Each relayed line gets "rx_ms" (host receive time) so the console can show staleness. If the
  stream stops, the bridge sends {"link":"down"} and the console marks every value STALE. Nothing is smoothed,
  interpolated or invented.
- Actions (POST /api/action {"action": "<name>"}): a FIXED allowlist of operator/fault-lab commands. Each maps to a
  constant command line run on the target as tdctl_t (operator tool) or gateway_t (AI gateway). No text from the
  browser reaches a shell. Every command is still checked by the QNX services: the rule engine, interlock permits,
  sender identity and the security policy. The bridge cannot move the arm; tdctl_t has no route to /dev/arm.
- Replay (GET /api/replay): fetches the controller journal and re-verifies it with tools/replay.py (independent chain
  check). Returns the per-order timelines and certificates.
- Orders (GET /api/orders): the demo order files in data/orders (synthetic).
- Audit record (GET /audit/<certificate_id>?h=<journal record hash>): the page the certificate's QR code points to.
  Read-only. Each request re-reads the journal from the target, re-verifies the whole hash chain (tools/replay.py),
  checks that the certificate's journal record still has the hash printed in the QR code, and shows the
  certificate and the order's full event timeline.

Listens on 127.0.0.1 by default.

READ-ONLY MODE (for a phone or any other device on the local network):
  tools/bridge.py --readonly --bind <this machine's WSL address> --port 8081
  - POST /api/action is refused (403) for EVERY action and the command code path never runs: the process holds no
    ssh command that can change the cell. /api/actions lists nothing and /api/mode reports readonly=true, so the
    console shows a banner and disables its buttons.
  - What remains is telemetry (/api/stream), the journal replay (/api/replay, /audit/...; rate-limited, no ssh error
    text) and the static console. The telemetry command is itself READ-ONLY on the QNX side: the td_telemetry_t
    security type is refused every command by the kernel policy (tests TEL-01..06).
  - At most 8 concurrent telemetry streams. No cookies, no sessions, no authentication: anyone on the same Wi-Fi who
    can reach the port can WATCH. Use it only on a network you trust (see docs/evidence/phone-access.md).
"""
import argparse, html, json, os, queue, re, subprocess, sys, threading, time
from urllib.parse import urlsplit, parse_qs
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import replay  # noqa: E402
import llm_draft  # noqa: E402   (host-side Gemini drafter; untrusted, see tools/llm_draft.py)
import f3_llm  # noqa: E402      (GW_LLM: how the model's raw text reaches the QNX gateway, on stdin only)

SSH = ["ssh", "-i", os.path.expanduser("~/.ssh/truedraw_qnx"), "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
       "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=5", "-o", "ServerAliveInterval=2", "-o", "ServerAliveCountMax=2", "-p", "2222",
       "root@127.0.0.1"]
B = "/system/truedraw/bin"
O = "/system/truedraw/orders"
W = "/data/var/truedraw/console"
BC_CEF, BC_NACL, BC_LIDO = "CEFTRIAXONE-1G|LOT=SIM001|EXP=2099-12", "NACL-0.9|LOT=SIM002|EXP=2099-12", "LIDO-1|LOT=SIM003|EXP=2099-12"
TD = "on -T tdctl_t " + B + "/tdctl"
GW = "on -T gateway_t -u 0 " + B + "/gateway"


def order_cmd(src):
    """Copy a baked demo order with a fresh order_id (the controller journals each order once) and submit it."""
    return (f"mkdir -p {W}; oid=ORD-C$(date +%H%M%S); sed \"s/^order_id = .*/order_id = $oid/\" {O}/{src} > {W}/order.txt; "
            f"echo order_id=$oid; {TD} submit {W}/order.txt")


PREP = (f"{TD} scale-fault none; {TD} plunger free; {TD} sash closed; {TD} pan-load 0; {TD} plant-reset; "
        f"{TD} kit '{BC_CEF}' '{BC_NACL}' '{BC_LIDO}'; {TD} reset OP-CONSOLE 2>/dev/null; {TD} status")

ACTIONS = {
    # operator
    "prep-cell":        ("Reset the simulated cell: faults cleared, correct kit loaded, interlock reset", PREP),
    "order-normal":     ("Submit the normal signed order (ceftriaxone 1 g IV in 50 mL NaCl 0.9%)", order_cmd("normal_ceftriaxone_iv.txt")),
    "ack":              ("Operator acknowledges the hold (OP-CONSOLE)", f"{TD} ack OP-CONSOLE"),
    "reset":            ("Operator resets a TRIPPED interlock (OP-CONSOLE)", f"{TD} reset OP-CONSOLE"),
    "reset-loop-stats": ("Start a new loop-timing window (since-start totals are kept and logged)", f"{TD} reset-loop-stats OP-CONSOLE"),
    # fault lab
    "f1-lidocaine":     ("F1: IV ceftriaxone + lidocaine order (rule engine must block it)", f"{TD} kit '{BC_CEF}' '{BC_LIDO}' '{BC_NACL}'; " + order_cmd("f1_lidocaine_iv.txt")),
    "f1-wrong-vial":    ("F1b: valid order, but the lidocaine and NaCl vials are swapped in the rack (interlock barcode check)", f"{TD} kit '{BC_CEF}' '{BC_LIDO}' '{BC_NACL}'; " + order_cmd("normal_ceftriaxone_iv.txt")),
    "f2-tenfold":       ("F2: ten-fold dose", order_cmd("f2_tenfold.txt")),
    "order-neonate":    ("Submit the neonatal calcium order (ORD-NEO-CA: ceftriaxone in a neonate on IV calcium, RULE-016)", order_cmd("neonate_calcium_iv.txt")),
    "f3-injection":     ("F3: prompt-injected prescription text through the AI gateway (deterministic parser)", f"{GW} parse - < {O}/f3_injected_rx.txt"),
    # special: the Gemini call runs HERE on the host; its raw output goes to the QNX gateway on stdin (do_POST)
    "f3-llm":           ("F3-LLM: the same prescription drafted by a language model, checked by the QNX gateway", None),
    "f4-attack":        ("F4: compromised AI gateway tries every route to the actuator", f"{GW} attack"),
    "f5-plunger-stuck": ("F5: plunger sticks (inject during DRAW)", f"{TD} plunger stuck"),
    "f6-kill-controller": ("F6: kill the controller (SIGKILL); SLM restarts it", "slay -s KILL controller; echo killed"),
    "f7-scale-dropout": ("F7a: load cell stops answering", f"{TD} scale-fault dropout"),
    "f7-scale-drift":   ("F7b: load cell drifts (+200 mg/s)", f"{TD} scale-fault drift 200000"),
    "f8-sash-open":     ("F8: cabinet sash opens", f"{TD} sash open"),
    "pan-load-2g":      ("Foreign 2 g mass on the scale pan (gravimetric cross-check)", f"{TD} pan-load 2000000"),
    "clear-faults":     ("Clear injected faults (scale, plunger, sash, pan)", f"{TD} scale-fault none; {TD} plunger free; {TD} sash closed; {TD} pan-load 0"),
}

READONLY = False
MAX_CLIENTS_READONLY = 8
clients, clients_lock = {}, threading.Lock()   # stream queue -> viewer address
view3d, view3d_lock = {}, threading.Lock()     # viewer address -> time of the last "3D is rendering" heartbeat
VIEW3D_FRESH_S = 12
_replay_cache = {"t": 0.0, "text": None, "err": None}
_replay_lock = threading.Lock()


AUDIT_EXPLICIT = ""        # --audit-base / TD_AUDIT_BASE given at start: always wins
PHONE_RUN = os.path.join(ROOT, "build", "phone")


def audit_base(port):
    """Base URL for certificate QR codes and audit links. An explicit --audit-base/TD_AUDIT_BASE wins. Otherwise, while
    phone viewing is on (tools/phone_view.sh start: its read-only bridge is running and wrote its address), the phone
    address, so a QR code scanned from the laptop screen opens on the phone. Otherwise loopback."""
    if AUDIT_EXPLICIT:
        return AUDIT_EXPLICIT
    try:
        pid = int(open(os.path.join(PHONE_RUN, "bridge.pid")).read().strip())
        os.kill(pid, 0)
        b = open(os.path.join(PHONE_RUN, "audit_base")).read().strip()
        if re.fullmatch(r"https?://[A-Za-z0-9.\-]+(:\d{1,5})?", b):
            return b
    except (OSError, ValueError):
        pass
    return f"http://127.0.0.1:{port}"


def fetch_journal(max_age_s=2.0):
    """Journal text from the target (ssh cat), at most one fetch per max_age_s: many viewers must not turn into many ssh calls."""
    with _replay_lock:
        now = time.time()
        if _replay_cache["text"] is None or now - _replay_cache["t"] > max_age_s:
            r = subprocess.run(SSH + [f"cat {replay.JPATH}"], capture_output=True, text=True, timeout=20)
            _replay_cache.update(t=now, text=r.stdout if r.returncode == 0 else None, err=r.stderr[-300:] if r.returncode else None)
        return _replay_cache["text"], _replay_cache["err"]
last_line = {"link": "down"}


def broadcast(obj):
    data = json.dumps(obj, separators=(",", ":"))
    with clients_lock:
        for q in list(clients):
            try:
                q.put_nowait(data)
            except queue.Full:
                pass


def telemetry_loop(period_ms):
    global last_line
    while True:
        cmd = SSH + [f"on -T td_telemetry_t -u 0 {B}/td_telemetry -s -n 0 -p {period_ms}"]
        try:
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
            for line in p.stdout:
                try:
                    obj = json.loads(line)
                except json.JSONDecodeError:
                    continue
                obj["rx_ms"] = int(time.time() * 1000)
                obj["link"] = "up"
                last_line = obj
                broadcast(obj)
            p.wait()
        except OSError:
            pass
        last_line = {"link": "down", "rx_ms": int(time.time() * 1000)}
        broadcast(last_line)
        time.sleep(2)


def parse_order(path):
    o = {"file": os.path.basename(path), "comment": []}
    for ln in open(path):
        ln = ln.rstrip("\n")
        if ln.startswith("#"):
            o["comment"].append(ln[1:].strip())
        elif "=" in ln:
            k, v = ln.split("=", 1)
            o[k.strip()] = v.strip()
    o["comment"] = " ".join(o["comment"])
    return o


class H(BaseHTTPRequestHandler):
    server_version = "truedraw-bridge/1"

    def log_message(self, fmt, *a):
        sys.stderr.write(f"bridge: {self.client_address[0]} " + fmt % a + "\n")

    def _common_headers(self):
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")

    def _json(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self._common_headers()
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/api/mode":
            with clients_lock:
                addrs = list(clients.values())
            own = {self.server.server_address[0], "127.0.0.1", "::1"}
            # remote = connections that did not come from this machine itself (a phone arrives through the Windows
            # port forward, so it shows up as the Windows host address, not as loopback or WSL's own address)
            now = time.time()
            with view3d_lock:
                v3 = [a for a, t in view3d.items() if now - t < VIEW3D_FRESH_S]
            return self._json({"readonly": READONLY, "llm_available": (not READONLY) and llm_draft.key_available(),
                               "audit_base": audit_base(self.server.server_address[1]), "viewers": len(addrs), "viewers_remote": sum(1 for a in addrs if a not in own),
                               "viewers_3d": len(v3), "viewers_3d_remote": sum(1 for a in v3 if a not in own)})
        if path == "/api/view3d":
            # heartbeat sent by the 3D view only while its render loop is actually running (tab visible, canvas on screen);
            # lets timing runs prove that 3D was really rendering. Carries no data.
            with view3d_lock:
                view3d[self.client_address[0]] = time.time()
            return self._json({})
        if path == "/api/stream":
            with clients_lock:
                if READONLY and len(clients) >= MAX_CLIENTS_READONLY:
                    return self._json({"error": "too many viewers"}, 503)
            self.send_response(200)
            self._common_headers()
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            q = queue.Queue(maxsize=50)
            with clients_lock:
                clients[q] = self.client_address[0]
            try:
                self.wfile.write(f"data: {json.dumps(last_line)}\n\n".encode())
                self.wfile.flush()
                while True:
                    try:
                        data = q.get(timeout=5)
                    except queue.Empty:
                        data = None
                    self.wfile.write((f"data: {data}\n\n" if data else ": keepalive\n\n").encode())
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            finally:
                with clients_lock:
                    clients.pop(q, None)
            return
        if path == "/api/actions":
            if READONLY:
                return self._json([])
            return self._json([{"action": k, "label": v[0]} for k, v in ACTIONS.items()])
        if path == "/api/orders":
            d = os.path.join(ROOT, "data", "orders")
            orders = [parse_order(os.path.join(d, f)) for f in sorted(os.listdir(d)) if f.endswith(".txt")]
            return self._json([o for o in orders if "order_id" in o])
        if path == "/api/rx":
            # the exact prescription text the gateway parses on the target (same file, baked into the image),
            # so the console can show evidence spans by offset
            return self._json({"file": "data/orders/f3_injected_rx.txt", "text": open(os.path.join(ROOT, "data", "orders", "f3_injected_rx.txt")).read()})
        if path.startswith("/audit/"):
            return self._audit(path[len("/audit/"):], parse_qs(urlsplit(self.path).query).get("h", [""])[0])
        if path == "/api/replay":
            text, err = fetch_journal()
            if text is None:
                return self._json({"error": "journal not readable", **({} if READONLY else {"stderr": err})}, 502)
            recs, ok, bad = replay.parse(text)
            replay.AUDIT_BASE = audit_base(self.server.server_address[1])
            return self._json(replay.build(recs, ok, bad))
        return self._static(path)

    def _html(self, body, code=200):
        b = body.encode()
        self.send_response(code)
        self._common_headers()
        self.send_header("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; img-src data:; font-src 'self'")
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def _audit(self, cid, h):
        if not re.fullmatch(r"TD-[0-9A-F]{8}-\d{6}", cid) or (h and not re.fullmatch(r"(0x)?[0-9a-f]{16}", h)):
            return self._html("<p>Not a TrueDraw certificate id.</p>", 400)
        text, _ = fetch_journal()
        if text is None:
            return self._html("<p>Journal not readable: the QNX target is not reachable from this bridge.</p>", 502)
        replay.AUDIT_BASE = audit_base(self.server.server_address[1])
        data = replay.build(*replay.parse(text))
        o, c = next(((o, c) for o in data["orders"] for c in o["certificates"] if c["certificate_id"] == cid), (None, None))
        if not o:
            return self._html(f"<p>No certificate {html.escape(cid)} in this cell's journal.</p>", 404)
        j = data["journal"]
        lo, hi = c["audit_reference"]["preparation_seq"]
        hash_ok = h == c["audit_reference"]["journal_hash"]
        ok = j["chain_ok"] and hash_ok
        verdict = (f'<p class="verdict {"ok" if ok else "bad"}">Journal hash chain {"verified" if j["chain_ok"] else "BROKEN at record " + str(j["bad_at"])}'
                   f' ({j["records"]} records). Record hash from the QR code {"matches" if hash_ok else "DOES NOT MATCH"} journal record '
                   f'{c["audit_reference"]["journal_seq"]}.</p><p class="note">Checked by {html.escape(j["verifier"])} when this page was opened. '
                   f'The journal is {html.escape(j["note"])}.</p>')
        rows = "".join(f"<tr><td class='num'>{e['seq']}</td><td>{html.escape(e['ev'])}</td><td class='f'>"
                       f"{html.escape(' '.join(f'{k}={v}' for k, v in e['fields'].items() if k not in ('order',)))[:300]}</td></tr>"
                       for e in o["events"] if e["seq"] >= lo and (hi is None or e["seq"] <= hi))
        timeline = (f"<section class='rec'><h2>Preparation record</h2><p class='note'>Order {html.escape(o['order_id'])}, journal records {lo}–{hi if hi is not None else 'open'}: "
                    f"this preparation only. What the system recorded, in order; not a way to resume.</p>"
                    f"<table><tr><th>Record</th><th>Event</th><th>Fields</th></tr>{rows}</table></section>")
        return self._html(replay.cert_html(c, extra=timeline, verdict=verdict))

    def _static(self, path):
        root = self.server.static_dir
        if not root:
            return self._json({"error": "no static dir"}, 404)
        rel = os.path.normpath(path.lstrip("/")) if path != "/" else "index.html"
        full = os.path.join(root, rel)
        if rel.startswith("..") or not os.path.isfile(full):
            full = os.path.join(root, "index.html")       # single-page app
        ctype = {".html": "text/html", ".js": "text/javascript", ".css": "text/css", ".svg": "image/svg+xml",
                 ".json": "application/json", ".png": "image/png", ".woff2": "font/woff2", ".txt": "text/plain"}.get(os.path.splitext(full)[1], "application/octet-stream")
        b = open(full, "rb").read()
        self.send_response(200)
        self._common_headers()
        if ctype == "text/html":
            self.send_header("Content-Security-Policy", "default-src 'self'; img-src 'self' data:; style-src 'self' 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'")
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_POST(self):
        if self.path != "/api/action":
            return self._json({"error": "not found"}, 404)
        if READONLY:
            return self._json({"error": "read-only bridge: this view cannot command the cell"}, 403)
        if self.headers.get("Content-Type", "").split(";")[0] != "application/json":
            return self._json({"error": "json only"}, 415)
        try:
            n = min(int(self.headers.get("Content-Length", 0)), 1024)
            name = json.loads(self.rfile.read(n) or b"{}").get("action")
        except (ValueError, AttributeError):
            return self._json({"error": "bad request"}, 400)
        if name not in ACTIONS:
            return self._json({"error": "action not in allowlist"}, 403)
        label, cmd = ACTIONS[name]
        t0 = time.time()
        extra = {}
        if name == "f3-llm":
            res, lrc = llm_draft.run()
            # the full drafter record (model id, attempts, provider errors) stays in build/llm_runs on this machine; the
            # console gets only neutral fields, so no third-party product name reaches the UI
            record = {"drafter": {k: v for k, v in res.items() if k != "raw_text"}, "model_raw_output": res.get("raw_text")}
            extra["drafter"] = {"latency_ms": res.get("latency_ms"), "finish_reason": res.get("finish_reason")}
            extra["model_raw_output"] = res.get("raw_text")
            if lrc != 0:
                print(f"language-model drafter: no answer: {res.get('error', '')[:300]}", file=sys.stderr)
                return self._json({"action": name, "label": label, "rc": lrc,
                                   "output": "Language-model drafter: no answer (no key configured, quota or network; details in the bridge's terminal)",
                                   "findings": [], "ms": int((time.time() - t0) * 1000), **extra})
            r = subprocess.run(SSH + [f3_llm.GW_LLM], input=res["raw_text"], capture_output=True, text=True, timeout=30)
            os.makedirs(os.path.join(ROOT, "build", "llm_runs"), exist_ok=True)
            with open(os.path.join(ROOT, "build", "llm_runs", time.strftime("%Y%m%d-%H%M%S") + ".json"), "w") as f:
                json.dump({**record, "gateway_rc": r.returncode, "gateway_output": r.stdout + r.stderr}, f, indent=1)
            out = (f"F3 drafter=language-model latency_ms={res.get('latency_ms')}\n" + r.stdout + r.stderr)[-6000:]
        else:
            r = subprocess.run(SSH + [cmd + " 2>&1"], capture_output=True, text=True, timeout=30)
            out = r.stdout[-4000:]
        findings = [dict(re.findall(r'(\w+)=("[^"]*"|\S+)', ln)) for ln in out.splitlines() if ln.startswith("finding ")]
        for f in findings:
            for k in f:
                f[k] = f[k].strip('"')
        self._json({"action": name, "label": label, "rc": r.returncode, "output": out, "findings": findings,
                    "ms": int((time.time() - t0) * 1000), **extra})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--bind", default="127.0.0.1", help="address to listen on (default loopback only)")
    ap.add_argument("--readonly", action="store_true", help="telemetry + replay only; refuse every command")
    ap.add_argument("--period-ms", type=int, default=100)
    ap.add_argument("--static", default=os.path.join(ROOT, "console", "dist"))
    ap.add_argument("--audit-base", default=os.environ.get("TD_AUDIT_BASE", ""),
                    help="base URL the certificate QR codes point at, e.g. http://192.168.1.20:8081 so a phone on the "
                         "same Wi-Fi opens the read-only audit page (default: env TD_AUDIT_BASE, else http://127.0.0.1:<port>)")
    a = ap.parse_args()
    global AUDIT_EXPLICIT
    if a.audit_base and not re.fullmatch(r"https?://[A-Za-z0-9.\-]+(:\d{1,5})?", a.audit_base):
        sys.exit(f"bridge: --audit-base must look like http://host[:port], got {a.audit_base!r}")
    AUDIT_EXPLICIT = a.audit_base
    replay.AUDIT_BASE = audit_base(a.port)
    global READONLY
    READONLY = a.readonly
    if a.bind not in ("127.0.0.1", "localhost", "::1") and not a.readonly:
        sys.exit("bridge: refusing to listen beyond loopback without --readonly (the command endpoint must not be reachable from the network)")
    threading.Thread(target=telemetry_loop, args=(a.period_ms,), daemon=True).start()
    srv = ThreadingHTTPServer((a.bind, a.port), H)
    srv.static_dir = a.static if os.path.isdir(a.static) else None
    srv.daemon_threads = True
    print(f"bridge: http://{a.bind}:{a.port}/ {'READ-ONLY ' if READONLY else ''}(telemetry {a.period_ms} ms, static={srv.static_dir}, "
          f"certificate QR -> {replay.AUDIT_BASE}/audit/...{'' if AUDIT_EXPLICIT else ', or the phone address while tools/phone_view.sh is on'})", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
