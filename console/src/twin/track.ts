// Short history of real telemetry samples for smooth rendering. The render head runs a little BEHIND the newest sample
// and moves between two consecutive real samples. It is clamped to the newest sample: it never extrapolates.
export type Pose = {
  tNs: number;        // plant timestamp of the sample (arm.t_ns)
  q1: number; q2: number;        // joint angles, millidegrees
  syringeUl: number;
  station: number; moving: boolean; plungerActive: boolean;   // discrete: held from the earlier sample of the pair
};
export type Eval = { q1: number; q2: number; syringeUl: number; station: number; moving: boolean; plungerActive: boolean; f: number; have: boolean };

const MAX_LAG_NS = 400e6;   // never lag the newest sample by more than 0.4 s
const START_LAG_NS = 200e6; // initial lag: about two 100 ms sample periods
const MAX_KEEP = 16;

export class Track {
  private buf: Pose[] = [];
  private head = NaN;
  push(p: Pose) {
    const last = this.buf[this.buf.length - 1];
    if (last && p.tNs < last.tNs - 1e9) { this.buf = []; this.head = NaN; }          // target restarted: timeline reset
    else if (last && p.tNs <= last.tNs) return;                                        // duplicate / out of order
    this.buf.push(p);
    if (this.buf.length > MAX_KEEP) this.buf.shift();
    if (Number.isNaN(this.head)) this.head = p.tNs - START_LAG_NS;
  }
  clear() { this.buf = []; this.head = NaN; }
  /** Advance the render head by real elapsed time (ns); clamp so it stays within [newest-0.4 s, newest]. */
  advance(dtNs: number) {
    const n = this.buf[this.buf.length - 1];
    if (!n || Number.isNaN(this.head)) return;
    this.head = Math.min(Math.max(this.head + dtNs, n.tNs - MAX_LAG_NS), n.tNs);
  }
  eval(): Eval {
    const n = this.buf.length;
    if (!n) return { q1: 0, q2: 0, syringeUl: 0, station: 0, moving: false, plungerActive: false, f: 0, have: false };
    let i = 0;
    while (i + 1 < n && this.buf[i + 1].tNs <= this.head) i++;
    const a = this.buf[i], b = this.buf[Math.min(i + 1, n - 1)];
    const f = b.tNs > a.tNs ? Math.min(1, Math.max(0, (this.head - a.tNs) / (b.tNs - a.tNs))) : 0;   // 0..1, never above 1
    const L = (x: number, y: number) => x + (y - x) * f;
    return { q1: L(a.q1, b.q1), q2: L(a.q2, b.q2), syringeUl: L(a.syringeUl, b.syringeUl), station: a.station, moving: a.moving, plungerActive: a.plungerActive, f, have: true };
  }
}
