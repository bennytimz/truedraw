// TrueDraw console screenshot driver: headless Chromium over the DevTools protocol (CDP). Node >= 22, no npm packages.
// Drives the console served by tools/bridge.py (default http://127.0.0.1:8080/; BASE=... to change) on a booted target.
//
//   node tools/shoot.mjs '<step>' '<step>' ...        FULL=1 makes every shot full-page
//
// Steps run in order in ONE browser session (the console keeps per-session state, e.g. the Fault lab's Observed column).
// Each step is a JSON object; every key is optional and they apply in this order:
//   w, h, mobile   viewport (mobile: true = 2x phone emulation); stays until the next step that sets w
//   hash           screen to show (#order-queue, #verify, #cell, #fault-lab, #certificate-replay); reload: true to reload
//   click          button whose text starts with this; ["Run", 2] = the third such button
//   eval           JavaScript to evaluate in the page (result printed)
//   wait           milliseconds to wait
//   waitText       wait (up to 60 s) until the page text contains this
//   waitGone       wait (up to 60 s) until the page text no longer contains this
//   api            bridge actions to POST to /api/action, e.g. ["ack", "prep-cell"] (allowlisted by the bridge)
//   out, full      write a PNG; full: true/false overrides FULL for this shot
//
// Browser: CHROME=/path/to/chrome, else the newest Playwright Chromium in ~/.cache/ms-playwright.
// Example (desktop queue, then the Gemini draft on Verify):
//   FULL=1 node tools/shoot.mjs '{"hash":"#order-queue","w":1440,"h":900,"wait":1000,"out":"queue.png"}' \
//     '{"hash":"#verify","click":"Draft with Gemini","wait":1000,"waitGone":"Asking Gemini","out":"verify.png"}'
import { spawn } from "node:child_process";
import { writeFileSync, mkdtempSync, rmSync, readdirSync, existsSync } from "node:fs";
import { tmpdir, homedir } from "node:os";
import { join } from "node:path";

function findChrome() {
  if (process.env.CHROME) return process.env.CHROME;
  const cache = join(homedir(), ".cache", "ms-playwright");
  const dirs = existsSync(cache) ? readdirSync(cache).filter((d) => /^chromium-\d+$/.test(d)).sort((a, b) => b.split("-")[1] - a.split("-")[1]) : [];
  for (const d of dirs) for (const sub of ["chrome-linux64", "chrome-linux"]) {
    const p = join(cache, d, sub, "chrome");
    if (existsSync(p)) return p;
  }
  throw new Error("no Chromium found: set CHROME=/path/to/chrome");
}

const BASE = process.env.BASE || "http://127.0.0.1:8080/";
const PORT = Number(process.env.CDP_PORT || 9333);
const prof = mkdtempSync(join(tmpdir(), "td-shoot-"));
const ch = spawn(findChrome(), ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${prof}`, "--no-first-run",
  "--hide-scrollbars", "--force-color-profile=srgb", "--use-angle=swiftshader", "--enable-unsafe-swiftshader", "about:blank"], { stdio: "ignore" });
const done = (code) => { ch.kill(); setTimeout(() => { rmSync(prof, { recursive: true, force: true }); process.exit(code); }, 500); };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let ws;
for (let i = 0; i < 50 && !ws; i++) {
  try {
    const p = (await (await fetch(`http://127.0.0.1:${PORT}/json`)).json()).find((x) => x.type === "page");
    if (p) ws = new WebSocket(p.webSocketDebuggerUrl);
  } catch { /* browser still starting */ }
  if (!ws) await sleep(200);
}
if (!ws) { console.error("could not reach the browser's DevTools port"); done(1); }
await new Promise((r) => ws.addEventListener("open", r));
let id = 0;
const pend = new Map();
ws.addEventListener("message", (e) => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); } });
const cdp = (method, params = {}) => new Promise((r) => { const i = ++id; pend.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
const js = async (expr) => (await cdp("Runtime.evaluate", { expression: expr, awaitPromise: true, returnByValue: true })).result?.result?.value;
const hasText = (t) => js(`document.body.innerText.includes(${JSON.stringify(t)})`);

const FULL = process.env.FULL === "1";
let loaded = null;
let vp = { width: 1440, height: 900, deviceScaleFactor: 1, mobile: false };
for (const arg of process.argv.slice(2)) {
  const s = JSON.parse(arg);
  if (s.w) { vp = { width: s.w, height: s.h, deviceScaleFactor: s.mobile ? 2 : 1, mobile: !!s.mobile }; await cdp("Emulation.setDeviceMetricsOverride", vp); }
  if (s.hash !== undefined && (s.reload || loaded === null)) { await cdp("Page.navigate", { url: BASE + s.hash }); loaded = s.hash; await sleep(2500); }
  else if (s.hash !== undefined && s.hash !== loaded) { await js(`location.hash=${JSON.stringify(s.hash)}`); loaded = s.hash; await sleep(800); }
  if (s.click) {
    const [txt, nth] = Array.isArray(s.click) ? s.click : [s.click, 0];
    const ok = await js(`(() => { const b=[...document.querySelectorAll('button')].filter(x=>x.textContent.trim().startsWith(${JSON.stringify(txt)}))[${Number(nth)}]; if(!b || b.disabled) return false; b.click(); return true; })()`);
    console.error(`click ${JSON.stringify(s.click)}: ${ok ? "ok" : "NOT FOUND OR DISABLED"}`);
  }
  if (s.eval) console.error("eval:", await js(s.eval));
  if (s.wait) await sleep(s.wait);
  if (s.waitText) { let i = 0; while (i++ < 120 && !(await hasText(s.waitText))) await sleep(500); console.error(`waitText ${JSON.stringify(s.waitText)}: ${i <= 120 ? "seen" : "TIMEOUT"}`); }
  if (s.waitGone) { let i = 0; while (i++ < 120 && (await hasText(s.waitGone))) await sleep(500); console.error(`waitGone ${JSON.stringify(s.waitGone)}: ${i <= 120 ? "gone" : "TIMEOUT"}`); }
  if (s.api) for (const a of s.api) {
    const rc = await js(`fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:${JSON.stringify(a)}})}).then(r=>r.json()).then(d=>d.rc ?? d.error)`);
    console.error(`api ${a}: rc=${rc}`);
    await sleep(2000);
  }
  if (s.out) {
    const full = s.full ?? FULL;
    if (full) { const H = await js("Math.max(document.documentElement.scrollHeight, document.body.scrollHeight)"); await cdp("Emulation.setDeviceMetricsOverride", { ...vp, height: H }); await sleep(700); }
    const r = await cdp("Page.captureScreenshot", { format: "png" });
    if (full) await cdp("Emulation.setDeviceMetricsOverride", vp);
    writeFileSync(s.out, Buffer.from(r.result.data, "base64"));
    console.error("wrote", s.out);
  }
}
done(0);
