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
        if (o->population > TD_POP_NEONATE || !(p->pop_mask & (1u << o->population)))
            add(res, TD_RULE_POPULATION, "POLICY:library-scope", "population %s outside library scope", td_population_str(o->population));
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

    int in_scope = p && o->population <= TD_POP_NEONATE && (p->pop_mask & (1u << o->population));
    int child = o->population == TD_POP_PEDIATRIC || o->population == TD_POP_NEONATE;
    const char *pop = td_population_str(o->population);
    /* neonate by the label's definition (<= 28 days) or by the declared population, whichever applies */
    int neo = o->population == TD_POP_NEONATE ||
              (p && p->neo_max_age_days.set && o->age_days != TD_AGE_UNKNOWN && o->age_days <= p->neo_max_age_days.value);

    if (p) {
        const td_val_t *cap = child && in_scope ? &p->ped_max_daily_dose_mg : &p->max_daily_dose_mg;
        if (o->dose_mg <= 0)
            add(res, TD_RULE_DOSE, "POLICY:input-sanity", "dose %d mg is not positive", o->dose_mg);
        else if (o->dose_mg > cap->value)
            add(res, TD_RULE_DOSE, cap->ref, "dose %d mg exceeds max total daily dose %d mg (%s)", o->dose_mg, cap->value, pop);
    }

    if (in_scope && child) {
        /* RULE-011: facts a paediatric/neonatal order must state. Unknown is never read as "no". */
        if (o->weight_g <= 0)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "weight not stated: required for %s mg/kg limit", pop);
        if (o->age_days == TD_AGE_UNKNOWN)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "age in days not stated: required for %s orders", pop);
        int pma_relevant = neo || (p->neo_premature_pma_weeks.set && o->age_days != TD_AGE_UNKNOWN &&
                                   o->age_days < p->neo_premature_pma_weeks.value * 7);
        if (pma_relevant && o->premature == TD_TRI_UNKNOWN)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "UNABLE_TO_DETERMINE: prematurity not stated");
        if (o->premature == TD_TRI_YES && o->gestational_age_weeks <= 0)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "UNABLE_TO_DETERMINE: gestational age not stated (premature)");
        if (neo && o->hyperbilirubinemic == TD_TRI_UNKNOWN)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "UNABLE_TO_DETERMINE: hyperbilirubinemia not stated (neonate)");
        if (neo && o->requires_calcium_iv == TD_TRI_UNKNOWN)
            add(res, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data", "UNABLE_TO_DETERMINE: calcium-containing IV need not stated (neonate)");

        /* RULE-012: weight-based dose; integer maths: dose_mg * 1000 <= mg_per_kg * weight_g */
        if (o->weight_g > 0 && o->dose_mg > 0 &&
            (int64_t)o->dose_mg * 1000 > (int64_t)p->ped_max_dose_mg_per_kg.value * o->weight_g)
            add(res, TD_RULE_DOSE_PER_KG, p->ped_max_dose_mg_per_kg.ref, "dose %d mg > %d mg/kg x %d.%03d kg (label max; indication not modelled)",
                o->dose_mg, p->ped_max_dose_mg_per_kg.value, o->weight_g / 1000, o->weight_g % 1000);
    }

    if (in_scope && p->neo_max_age_days.set && o->age_days != TD_AGE_UNKNOWN) {
        /* RULE-013: declared population must agree with the label's neonate definition */
        int lim = p->neo_max_age_days.value;
        if (o->population == TD_POP_NEONATE && o->age_days > lim)
            add(res, TD_RULE_NEONATE_AGE, p->neo_max_age_days.ref, "neonate order but age %d days > %d days", o->age_days, lim);
        else if (o->population != TD_POP_NEONATE && o->age_days <= lim)
            add(res, TD_RULE_NEONATE_AGE, p->neo_max_age_days.ref, "%s order but age %d days <= %d days (a neonate)", pop, o->age_days, lim);
    }
    if (in_scope && p->neo_premature_pma_weeks.set && o->premature == TD_TRI_YES && o->gestational_age_weeks > 0 &&
        o->age_days != TD_AGE_UNKNOWN) {
        /* RULE-014: postmenstrual age = gestational age + chronological age */
        int pma_days = o->gestational_age_weeks * 7 + o->age_days;
        if (pma_days < p->neo_premature_pma_weeks.value * 7)
            add(res, TD_RULE_PREMATURE, p->neo_premature_pma_weeks.ref, "premature, postmenstrual age %dw%dd < %d weeks: contraindicated",
                pma_days / 7, pma_days % 7, p->neo_premature_pma_weeks.value);
    }
    if (in_scope && neo && p->neo_hyperbili_contraindicated.value == 1 && o->hyperbilirubinemic == TD_TRI_YES)
        add(res, TD_RULE_HYPERBILI, p->neo_hyperbili_contraindicated.ref, "hyperbilirubinemic neonate: contraindicated");
    if (in_scope && neo && p->neo_calcium_iv_contraindicated.value == 1 && o->requires_calcium_iv == TD_TRI_YES) {
        if (o->route == TD_ROUTE_IM)
            /* Not label text: S1 notes no reported IM-calcium interaction; TrueDraw blocks IM too, by caution */
            add(res, TD_RULE_NEO_CALCIUM, "POLICY:neonate-calcium-IM-caution",
                "neonate needs Ca IV; label notes no reported IM-Ca interaction; TrueDraw blocks by caution");
        else
            add(res, TD_RULE_NEO_CALCIUM, p->neo_calcium_iv_contraindicated.ref,
                "neonate requiring calcium-containing IV solutions: contraindicated");
    }

    if (o->final_volume_ul <= 0) {
        add(res, TD_RULE_VOLUME, "POLICY:input-sanity", "final volume %d uL is not positive", o->final_volume_ul);
    } else if (p && o->route <= TD_ROUTE_IM && o->dose_mg > 0) {
        const td_val_t *mx = &p->route[o->route].max_conc_mg_per_ml;
        /* concentration in ug/mL = dose_mg * 1e6 / volume_uL (integer, no float rounding surprises) */
        int64_t conc_ug_per_ml = (int64_t)o->dose_mg * 1000000 / o->final_volume_ul;
        if (mx->set && conc_ug_per_ml > (int64_t)mx->value * 1000)
            add(res, TD_RULE_CONC, mx->ref, o->route == TD_ROUTE_IV
                    ? "%lld.%03lld mg/mL > %d mg/mL IV infusion range per label; direct IV injection not modelled"
                    : "%lld.%03lld mg/mL exceeds %d mg/mL",
                (long long)(conc_ug_per_ml / 1000), (long long)(conc_ug_per_ml % 1000), mx->value);
    }
}
