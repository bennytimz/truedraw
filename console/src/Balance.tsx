import type { Telemetry } from "./types";
import { ok } from "./telemetry";

/** Signature element 2: the analytical-balance readout. Large main digits, smaller trailing (milligram) digit, unit.
 *  Every digit shown is the raw /dev/scale reading from the newest telemetry line; nothing is held or smoothed.
 *  - While the controller is WEIGHING with the syringe on the pan, each new reading briefly flickers in (the noise of
 *    the simulated load cell is real telemetry, so the digits genuinely move) and the readout says "settling".
 *  - When the controller has accepted the weighing (it reports the stable reading and moves on), a "stable" mark
 *    locks in. This is the console's only orchestrated animation; it is removed under prefers-reduced-motion. */
export function Balance({ t, stale, size = "lg" }: { t: Telemetry; stale: boolean; size?: "lg" | "md" }) {
  const sc = ok(t.scale) ? t.scale : undefined;
  const c = ok(t.ctrl) ? t.ctrl : undefined;
  const arm = ok(t.arm) ? t.arm : undefined;
  const onPan = !!arm && arm.station === 3 && !arm.moving;
  const phase: "off" | "settling" | "stable" | "live" =
    !sc || stale ? "off" : c?.state === "WEIGH" && onPan ? "settling"
      : onPan && ["INDEPENDENT_CHECK", "RELEASE_READY", "RELEASED"].includes(c?.state ?? "") ? "stable" : "live";
  const bad = !!sc && (sc.fault || sc.stale);
  let main = "– –.– –", tail = "–";
  if (sc && !stale) {
    const g = sc.mass_ug / 1e6;
    const s = g.toFixed(3);                       // grams to the milligram
    main = s.slice(0, -1); tail = s.slice(-1);
  }
  const why = !sc ? (t.scale ? "load cell not answering" : "no telemetry") : stale ? "telemetry stale" : sc.fault ? "driver fault: repeated read failures" : sc.stale ? "latest read failed: showing last good sample" : "";
  return (
    <div className={`balance bal-${size} ${bad || stale || !sc ? "bal-bad" : ""}`} aria-label="Scale reading">
      <div className="bal-window">
        <span className={`bal-digits num ${phase === "settling" ? "bal-flicker" : ""}`} key={phase === "settling" ? main + tail : "x"}>
          <span className="bal-main">{main}</span><span className="bal-tail">{tail}</span>
        </span>
        <span className="bal-unit">g</span>
      </div>
      <div className="bal-status">
        {phase === "stable" ? <span className="bal-stable" title="The controller accepted this weighing as stable (spread within its limit)"><span className="bal-mark" aria-hidden="true" />Stable</span>
          : phase === "settling" ? <span className="bal-settle">Settling: the controller is collecting readings</span>
          : phase === "live" ? <span className="bal-live">Live reading</span> : null}
        {why && <span className="bal-why">{why}</span>}
      </div>
    </div>
  );
}
