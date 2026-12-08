// TrueDraw demo-video capture: Playwright drives the console (served by tools/bridge.py on a booted target) and the
// browser's own screencast supplies the frames (JPEG, high quality, with their real timestamps). Not shipped.
//
//   node tools/video/capture.mjs <take.json> <outdir>
//
// take.json: { "w":1600, "h":900, "dpr":1.5, "mobile":false, "url":"http://127.0.0.1:8080/#cell", "steps":[ ... ] }
// Each step is an object; keys run in this order:
//   api       ["prep-cell", ...]  bridge actions, POSTed to /api/action (the bridge allowlists them)
//   goto      hash to show, e.g. "#cell/3d"
//   click     button text prefix, or [text, nth]
//   css       CSS selector to click
//   eval      JavaScript run in the page
//   style     CSS text for presentation only (e.g. the 3D canvas full-window); replaces the previous style step
//   rec       true = start recording frames, false = stop
//   mark      name: writes the current recording time to marks.json (used by the editor to cut)
//   wait      ms
//   waitText / waitGone   page text to wait for (max: seconds, default 60)
//   until     JavaScript expression polled every 200 ms (90 s max) until truthy; then 'after' ms
//   scroll    { "to": <px or "bottom">, "ms": duration, "el": optional CSS selector of the scroller }  eased scroll
// Output: <outdir>/f%06d.jpg, frames.json ([{f, t}] t = seconds since rec start), marks.json, log.txt
import { chromium } from "playwright-core";
import { readFileSync, writeFileSync, mkdirSync, readdirSync, existsSync, rmSync } from "node:fs";
import { join } from "node:path";
import { homedir } from "node:os";

const [takeFile, out] = process.argv.slice(2);
const take = JSON.parse(readFileSync(takeFile, "utf8"));
const BASE = process.env.BASE || "http://127.0.0.1:8080/";
if (existsSync(out)) rmSync(out, { recursive: true });
mkdirSync(out, { recursive: true });
const log = [];
const say = (s) => { const l = `${new Date().toISOString()} ${s}`; log.push(l); console.error(l); };

function chrome() {
  const cache = join(homedir(), ".cache", "ms-playwright");
  for (const d of readdirSync(cache).filter((d) => /^chromium-\d+$/.test(d)).sort().reverse())
    for (const sub of ["chrome-linux64", "chrome-linux"]) { const p = join(cache, d, sub, "chrome"); if (existsSync(p)) return p; }
  throw new Error("no chromium");
}

// A visible window on the GPU (WSLg: Mesa's d3d12 driver, GALLIUM_DRIVER=d3d12): the 3D view runs at its 30 fps cap there,
// against 1-2 fps with software GL. The window opens on the desktop while a take records.
process.env.GALLIUM_DRIVER ||= "d3d12";
const browser = await chromium.launch({ executablePath: chrome(), headless: false,
  args: ["--hide-scrollbars", "--force-color-profile=srgb", "--use-angle=gl", "--ignore-gpu-blocklist", "--font-render-hinting=none",
         "--disable-background-timer-throttling", ...(take.forceDpr ? [`--force-device-scale-factor=${take.forceDpr}`] : []), "--disable-renderer-backgrounding", "--disable-backgrounding-occluded-windows"] });
const ctx = await browser.newContext({ viewport: { width: take.w, height: take.h }, deviceScaleFactor: take.forceDpr || take.dpr || 1, isMobile: !!take.mobile,
  hasTouch: !!take.mobile, reducedMotion: "no-preference", colorScheme: "light" });
const page = await ctx.newPage();
const cdp = await ctx.newCDPSession(page);
const frames = [];
const marks = {};
let recording = false, t0 = 0, n = 0, pending = 0;
cdp.on("Page.screencastFrame", async ({ data, metadata, sessionId }) => {
  cdp.send("Page.screencastFrameAck", { sessionId }).catch(() => {});
  if (!recording) return;
  const f = `f${String(n++).padStart(6, "0")}.jpg`;
  pending++;
  writeFileSync(join(out, f), Buffer.from(data, "base64"));
  frames.push({ f, t: +(metadata.timestamp - t0).toFixed(4) });
  pending--;
});
// Heartbeat: the screencast sends nothing while the page does not repaint (and can stall in a long idle wait), so
// while recording, a screenshot is taken whenever the newest frame is older than 0.7 s.
let snapping = false;
setInterval(async () => {
  if (!recording || snapping) return;
  const tNow = Date.now() / 1000 - t0;
  if (frames.length && tNow - frames[frames.length - 1].t < 0.7) return;
  snapping = true;
  try {
    const { data } = await cdp.send("Page.captureScreenshot", { format: "jpeg", quality: 93 });
    if (recording) { const f = `f${String(n++).padStart(6, "0")}.jpg`; writeFileSync(join(out, f), Buffer.from(data, "base64")); frames.push({ f, t: +tNow.toFixed(4), snap: 1 }); }
  } catch { /* page busy */ }
  snapping = false;
}, 250);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const text = () => page.evaluate(() => document.body.innerText);

await page.goto(take.url || BASE + "#cell", { waitUntil: "load" });
await sleep(2500);
// a second, read-only telemetry subscription for the driver's own waits (until: "S().ctrl.state === 'DRAW'")
await page.evaluate(() => { window.__td = {}; window.S = () => window.__td; const es = new EventSource("/api/stream"); es.onmessage = (e) => { try { window.__td = JSON.parse(e.data); } catch {} }; });
for (const s of take.steps) {
  if (s.api) for (const a of s.api) {
    const r = await page.evaluate(async (a) => { const x = await fetch("/api/action", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ action: a }) }); return x.status + " " + (await x.text()).slice(0, 300); }, a);
    say(`api ${a}: ${r.replace(/\s+/g, " ")}`);
  }
  if (s.style !== undefined) { await page.evaluate((c) => { let e = document.getElementById("td-video-style"); if (!e) { e = document.createElement("style"); e.id = "td-video-style"; document.head.appendChild(e); } e.textContent = c; }, s.style); await sleep(400); say("style set"); }
  if (s.goto !== undefined) { await page.evaluate((h) => { location.hash = h; }, s.goto); await sleep(900); say(`goto ${s.goto}`); }
  if (s.click) {
    const [txt, nth] = Array.isArray(s.click) ? s.click : [s.click, 0];
    const ok = await page.evaluate(([txt, nth]) => { const b = [...document.querySelectorAll("button, summary")].filter((x) => x.textContent.trim().startsWith(txt))[nth]; if (!b || b.disabled) return false; b.click(); return true; }, [txt, nth]);
    say(`click ${JSON.stringify(s.click)}: ${ok ? "ok" : "NOT FOUND/DISABLED"}`);
    if (!ok && !s.optional) { say("ABORT"); break; }
  }
  if (s.css) { await page.click(s.css); say(`css ${s.css}`); }
  if (s.eval) say(`eval: ${JSON.stringify(await page.evaluate(s.eval))}`);
  if (s.rec === true) {
    await cdp.send("Page.startScreencast", { format: "jpeg", quality: 93, maxWidth: 4000, maxHeight: 4000, everyNthFrame: 1 });
    recording = true; t0 = Date.now() / 1000; say("rec start");
  }
  if (s.mark) { marks[s.mark] = +(Date.now() / 1000 - t0).toFixed(3); say(`mark ${s.mark} ${marks[s.mark]}`); }
  if (s.wait) await sleep(s.wait);
  if (s.waitText) { const mx = (s.max || 60) * 2; let i = 0; while (i++ < mx && !(await text()).includes(s.waitText)) await sleep(500); say(`waitText ${s.waitText}: ${i <= mx ? "seen" : "TIMEOUT"}`); }
  if (s.waitGone) { const mx = (s.max || 60) * 2; let i = 0; while (i++ < mx && (await text()).includes(s.waitGone)) await sleep(500); say(`waitGone ${s.waitGone}: ${i <= mx ? "gone" : "TIMEOUT"}`); }
  if (s.until) { let i = 0, v; while (i++ < 450 && !(v = await page.evaluate(s.until).catch(() => false))) await sleep(200); say(`until ${s.until}: ${v ? "true" : "TIMEOUT"}`); }
  if (s.after) await sleep(s.after);
  if (s.scroll) {
    const { to, ms, el } = s.scroll;
    await page.evaluate(async ({ to, ms, el }) => {
      const sc = el ? document.querySelector(el) : document.scrollingElement;
      const from = sc.scrollTop, end = to === "bottom" ? sc.scrollHeight - sc.clientHeight : to;
      const t0 = performance.now();
      await new Promise((res) => { const f = (t) => { const k = Math.min(1, (t - t0) / ms); const e = k < 0.5 ? 2 * k * k : 1 - (-2 * k + 2) ** 2 / 2; sc.scrollTop = from + (end - from) * e; k < 1 ? requestAnimationFrame(f) : res(); }; requestAnimationFrame(f); });
    }, { to, ms, el });
    say(`scroll to ${to}`);
  }
  if (s.rec === false) { recording = false; await cdp.send("Page.stopScreencast"); say("rec stop"); }
}
if (recording) { recording = false; await cdp.send("Page.stopScreencast"); }
await sleep(300);
// screencast timestamps are page-clock seconds; rebase on the first frame if t0 was taken from a different clock
if (frames.length && Math.abs(frames[0].t) > 1e5) { const b = frames[0].t; for (const x of frames) x.t = +(x.t - b).toFixed(4); }
frames.sort((a, b) => a.t - b.t);
writeFileSync(join(out, "frames.json"), JSON.stringify(frames));
writeFileSync(join(out, "marks.json"), JSON.stringify(marks, null, 1));
writeFileSync(join(out, "log.txt"), log.join("\n") + "\n");
say(`${frames.length} frames`);
await browser.close();
process.exit(0);
