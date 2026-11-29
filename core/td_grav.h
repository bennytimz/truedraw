/*
 * Gravimetric model (independent software cross-check). Integer arithmetic only.
 *
 *   net_ug          = gross_ug - tare_ug
 *   expected_net_ug = target_ul * density_ug_per_ul
 *   est_volume_nl   = net_ug * 1000 / density_ug_per_ul          (1 ug at 1 ug/uL = 1 uL = 1000 nL)
 *   deviation_ug    = net_ug - expected_net_ug
 *   deviation_ppm   = 1e6 * deviation_ug / expected_net_ug        (= volume deviation, same density)
 *   tolerance_ug    = expected_net_ug * tolerance_ppm / 1e6
 *   PASS  iff  |deviation_ug| + uncertainty_ug <= tolerance_ug     (guard band: uncertainty counts against PASS)
 *
 * DENSITY IS ASSUMED. Neither cited label (S1, S2) states a density or specific gravity for the
 * reconstituted/diluted preparation, and no other source has been reviewed, so TrueDraw uses the
 * nominal value 1.000 g/mL as a labelled ENGINEERING ASSUMPTION (docs/clinical/gravimetric-model.md).
 * Any real difference between the true density and the assumed one appears as a systematic volume
 * error that this check cannot see. In the simulation the plant uses the same 1.000 g/mL, so the
 * cross-check is blind to density error by construction (common cause).
 *
 * TOLERANCE is a configurable ENGINEERING DEMONSTRATION THRESHOLD (default 2 %), not a clinical
 * acceptance criterion. UNCERTAINTY is from the SYNTHETIC scale model: two readings (tare, gross),
 * each +-2 mg noise -> 4 mg worst case.
 */
#ifndef TD_GRAV_H
#define TD_GRAV_H

#include <stdint.h>

#define TD_GRAV_DENSITY_ASSUMED_UG_PER_UL 1000    /* 1.000 g/mL: ASSUMED, see above */
#define TD_GRAV_DENSITY_STATUS            "ASSUMED"
#define TD_GRAV_TOLERANCE_PPM_DEFAULT     20000   /* 2 %: engineering demonstration threshold */
#define TD_GRAV_UNCERTAINTY_UG            4000    /* 2 x +-2 mg (SYNTHETIC scale noise model) */

typedef struct {
    int64_t tare_ug, gross_ug, net_ug;
    int32_t target_ul, density_ug_per_ul, tolerance_ppm;
    int64_t expected_net_ug, est_volume_nl, deviation_ug, tolerance_ug, uncertainty_ug;
    int32_t deviation_ppm;
    int     pass;
    const char *why;          /* reason for FAIL / invalid input, NULL on PASS */
} td_grav_t;

/* Returns 0 if inputs were valid (g->pass says the verdict), -1 if invalid (g->pass = 0). */
int td_grav_eval(td_grav_t *g, int64_t tare_ug, int64_t gross_ug, int32_t target_ul,
                 int32_t density_ug_per_ul, int32_t tolerance_ppm, int64_t uncertainty_ug);

#endif
