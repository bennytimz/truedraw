#include "td_rules.h"

#include <stdio.h>
#include <string.h>

static void add(td_rule_result_t *r, const char *rule, const char *ref, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

#include <stdarg.h>
static void add(td_rule_result_t *r, const char *rule, const char *ref, const char *fmt, ...)
{
    r->verdict = TD_VERDICT_FAIL;
    if (r->n_findings >= TD_MAX_FINDINGS) return;   /* verdict already FAIL; extra findings dropped */
    td_finding_t *f = &r->findings[r->n_findings++];
    td_strlcpy(f->rule_id, rule, sizeof(f->rule_id));
    td_strlcpy(f->ref, ref, sizeof(f->ref));
    va_list ap;
    va_start(ap, fmt); vsnprintf(f->msg, sizeof(f->msg), fmt, ap); va_end(ap);
}

static const td_item_t *find(const td_item_t *items, int n, const char *id)
{
    for (int i = 0; i < n; i++) if (!strcmp(items[i].id, id)) return &items[i];
    return NULL;
}

void td_rules_eval(const td_druglib_t *lib, const td_order_t *o, td_rule_result_t *res)
{
    memset(res, 0, sizeof(*res));
    res->verdict = TD_VERDICT_PASS;
    res->order_hash = td_order_hash(o);

    /* RULE-001: human gate. Demo identities use the PHARM- prefix; this is a placeholder for
     * real authentication, which is out of scope for the prototype. */
    if (strncmp(o->approved_by, "PHARM-", 6) != 0 || o->approved_by[6] == 0)
        add(res, TD_RULE_APPROVAL, "POLICY:pharmacist-gate", "order not approved by a pharmacist");

    const td_product_t *p = td_druglib_product(lib, o->product_id);
    if (!p) {
        add(res, TD_RULE_PRODUCT, "POLICY:library-only", "product %s not in drug library", o->product_id);
    } else {
        if (!(p->pop_mask & (1u << o->population)))
            add(res, TD_RULE_POPULATION, p->pop_ref, "population %s outside library scope", td_population_str(o->population));
        if (o->route > TD_ROUTE_IM || !(p->routes_mask & (1u << o->route)))
            add(res, TD_RULE_ROUTE, p->routes_ref, "route %s not allowed for %s", td_route_str(o->route), p->id);
    }

    if (!td_druglib_diluent(lib, o->diluent_id))
        add(res, TD_RULE_DILUENT_KNOWN, "POLICY:library-only", "diluent %s not in drug library", o->diluent_id);

    if (p && o->route <= TD_ROUTE_IM && (p->routes_mask & (1u << o->route))) {
        const td_route_rules_t *rr = &p->route[o->route];
        const td_item_t *forb = find(rr->forbidden, rr->n_forbidden, o->diluent_id);
        if (forb)
            add(res, TD_RULE_DIL_FORBIDDEN, forb->ref, "%s must not be used for %s %s",
                o->diluent_id, td_route_str(o->route), p->generic);
        else if (!find(rr->allowed, rr->n_allowed, o->diluent_id))
            add(res, TD_RULE_DIL_ALLOWED, rr->n_allowed ? rr->allowed[0].ref : "POLICY:library-only",
                "%s not listed as compatible for %s %s", o->diluent_id, td_route_str(o->route), p->generic);
    }

    if (p) {
        if (o->dose_mg <= 0)
            add(res, TD_RULE_DOSE, "POLICY:input-sanity", "dose %d mg is not positive", o->dose_mg);
        else if (o->dose_mg > p->max_daily_dose_mg.value)
            add(res, TD_RULE_DOSE, p->max_daily_dose_mg.ref, "dose %d mg exceeds max total daily dose %d mg",
                o->dose_mg, p->max_daily_dose_mg.value);
    }

    if (o->final_volume_ul <= 0) {
        add(res, TD_RULE_VOLUME, "POLICY:input-sanity", "final volume %d uL is not positive", o->final_volume_ul);
    } else if (p && o->route <= TD_ROUTE_IM && o->dose_mg > 0) {
        const td_val_t *mx = &p->route[o->route].max_conc_mg_per_ml;
        /* concentration in ug/mL = dose_mg * 1e6 / volume_uL (integer, no float rounding surprises) */
        int64_t conc_ug_per_ml = (int64_t)o->dose_mg * 1000000 / o->final_volume_ul;
        if (mx->set && conc_ug_per_ml > (int64_t)mx->value * 1000)
            add(res, TD_RULE_CONC, mx->ref, "concentration %lld.%03lld mg/mL exceeds %d mg/mL",
                (long long)(conc_ug_per_ml / 1000), (long long)(conc_ug_per_ml % 1000), mx->value);
    }
}
