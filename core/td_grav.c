#include "td_grav.h"
#include <string.h>

int td_grav_eval(td_grav_t *g, int64_t tare_ug, int64_t gross_ug, int32_t target_ul,
                 int32_t density_ug_per_ul, int32_t tolerance_ppm, int64_t uncertainty_ug)
{
    memset(g, 0, sizeof(*g));
    g->tare_ug = tare_ug; g->gross_ug = gross_ug; g->target_ul = target_ul;
    g->density_ug_per_ul = density_ug_per_ul; g->tolerance_ppm = tolerance_ppm; g->uncertainty_ug = uncertainty_ug;
    if (target_ul <= 0 || target_ul > 1000000)            { g->why = "invalid target volume"; return -1; }
    if (density_ug_per_ul <= 0 || density_ug_per_ul > 5000) { g->why = "invalid density"; return -1; }
    if (tolerance_ppm <= 0 || tolerance_ppm > 200000)     { g->why = "invalid tolerance"; return -1; }
    if (uncertainty_ug < 0)                               { g->why = "invalid uncertainty"; return -1; }
    if (tare_ug <= 0 || gross_ug <= 0)                    { g->why = "missing tare or gross reading"; return -1; }
    g->net_ug = gross_ug - tare_ug;
    g->expected_net_ug = (int64_t)target_ul * density_ug_per_ul;
    g->est_volume_nl = g->net_ug * 1000 / density_ug_per_ul;
    g->deviation_ug = g->net_ug - g->expected_net_ug;
    g->deviation_ppm = (int32_t)(g->deviation_ug * 1000000 / g->expected_net_ug);
    g->tolerance_ug = g->expected_net_ug * tolerance_ppm / 1000000;
    int64_t a = g->deviation_ug < 0 ? -g->deviation_ug : g->deviation_ug;
    if (g->net_ug <= 0) { g->why = "net mass not positive"; return 0; }
    g->pass = a + uncertainty_ug <= g->tolerance_ug;
    g->why = g->pass ? NULL : "deviation + uncertainty exceeds tolerance";
    return 0;
}
