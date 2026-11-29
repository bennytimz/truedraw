/* Host tests for core/td_grav.c (gravimetric cross-check maths). */
#include <stdio.h>
#include "td_grav.h"

static int np, nf;
#define CHECK(c) do { if (c) np++; else { nf++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    td_grav_t g;
    const int32_t D = TD_GRAV_DENSITY_ASSUMED_UG_PER_UL, T = TD_GRAV_TOLERANCE_PPM_DEFAULT;
    const int64_t U = TD_GRAV_UNCERTAINTY_UG;
    /* exact: 20 g tare, 50 mL -> 50 g net */
    CHECK(td_grav_eval(&g, 20000000, 70000000, 50000, D, T, U) == 0 && g.pass);
    CHECK(g.net_ug == 50000000 && g.expected_net_ug == 50000000 && g.est_volume_nl == 50000000 && g.deviation_ppm == 0);
    CHECK(g.tolerance_ug == 1000000);
    /* boundary with guard band: |dev| + 4 mg <= 1 g */
    CHECK(td_grav_eval(&g, 20000000, 70000000 + 996000, 50000, D, T, U) == 0 && g.pass);
    CHECK(td_grav_eval(&g, 20000000, 70000000 + 996001, 50000, D, T, U) == 0 && !g.pass && g.why);
    CHECK(td_grav_eval(&g, 20000000, 70000000 - 996001, 50000, D, T, U) == 0 && !g.pass);
    CHECK(g.deviation_ppm == -19920);
    /* 10 % short fill (5 g) fails; +2 g foreign mass fails */
    CHECK(td_grav_eval(&g, 20000000, 65000000, 50000, D, T, U) == 0 && !g.pass && g.deviation_ppm == -100000);
    CHECK(td_grav_eval(&g, 20000000, 72000000, 50000, D, T, U) == 0 && !g.pass);
    /* empty syringe weighed as "gross" */
    CHECK(td_grav_eval(&g, 20000000, 20000000, 50000, D, T, U) == 0 && !g.pass);
    /* invalid inputs never pass */
    CHECK(td_grav_eval(&g, 0, 70000000, 50000, D, T, U) == -1 && !g.pass);
    CHECK(td_grav_eval(&g, 20000000, 70000000, 0, D, T, U) == -1 && !g.pass);
    CHECK(td_grav_eval(&g, 20000000, 70000000, 50000, 0, T, U) == -1 && !g.pass);
    CHECK(td_grav_eval(&g, 20000000, 70000000, 50000, D, 0, U) == -1 && !g.pass);
    CHECK(td_grav_eval(&g, 20000000, 70000000, 50000, D, T, -1) == -1 && !g.pass);
    /* a different (hypothetical) density changes the estimated volume, not the verdict logic */
    CHECK(td_grav_eval(&g, 20000000, 70250000, 50000, 1005, T, U) == 0 && g.pass && g.est_volume_nl == 50000000);
    printf("RESULT test_grav pass=%d fail=%d\n", np, nf);
    return nf ? 1 : 0;
}
