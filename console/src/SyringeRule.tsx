import { TOLERANCE_PPM } from "./domain";

const CAP_ML = 60;   // simulated syringe capacity (console twin uses the same 60 mL; plant holds the volume)

/** Signature element 3: the syringe's contents on a graduated rule, like the barrel of a 60 mL syringe.
 *  Fill = simulated syringe volume (sim truth). Target line = the order's final volume. Band = the gravimetric tolerance,
 *  an ENGINEERING demonstration threshold (core/td_grav.h), not a clinical acceptance criterion. */
export function SyringeRule({ ul, targetUl, fluid, stale, label = "Syringe" }: { ul?: number; targetUl?: number; fluid: "ceftriaxone" | "nacl" | "lidocaine" | "none"; stale: boolean; label?: string }) {
  const W = 600, H = 64, x0 = 14, x1 = W - 14, y = 22;
  const X = (ml: number) => x0 + ((x1 - x0) * Math.max(0, Math.min(CAP_ML, ml))) / CAP_ML;
  const ml = ul !== undefined ? ul / 1000 : undefined;
  const tgt = targetUl ? targetUl / 1000 : undefined;
  const tol = tgt ? (tgt * TOLERANCE_PPM) / 1e6 : 0;
  const ticks = Array.from({ length: CAP_ML + 1 }, (_, i) => i);
  return (
    <figure className={`srule ${stale ? "is-stale-fig" : ""}`}>
      <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label={`Syringe ${ml === undefined ? "unknown" : ml.toFixed(2) + " mL"}${tgt ? `, target ${tgt} mL` : ""}`}>
        <rect x={x0} y={y - 10} width={x1 - x0} height={20} rx="3" className="srule-barrel" />
        {ml !== undefined && !stale && <rect x={x0} y={y - 9} width={X(ml) - x0} height={18} className={`srule-fill fl-${fluid}`} />}
        {tgt && <rect x={X(tgt - tol)} y={y - 14} width={Math.max(2, X(tgt + tol) - X(tgt - tol))} height={28} className="srule-band" />}
        {tgt && <line x1={X(tgt)} x2={X(tgt)} y1={y - 16} y2={y + 16} className="srule-target" />}
        {ticks.map((i) => <line key={i} x1={X(i)} x2={X(i)} y1={y + 10} y2={y + 10 + (i % 10 === 0 ? 9 : i % 5 === 0 ? 6 : 3)} className="srule-tick" />)}
        {ticks.filter((i) => i % 10 === 0).map((i) => <text key={i} x={X(i)} y={H - 2} className="srule-lbl">{i}</text>)}
      </svg>
      <figcaption>
        <span>{label} <b className="num">{ml === undefined || stale ? "–" : ml.toFixed(2)}</b> mL</span>
        {tgt ? <span>Target <b className="num">{tgt.toFixed(2)}</b> mL, band ±{(TOLERANCE_PPM / 1e4).toFixed(0)} % (engineering threshold)</span> : <span>No order target</span>}
      </figcaption>
    </figure>
  );
}
