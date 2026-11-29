/* Host unit tests: order parser, drug library provenance enforcement, rule engine. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "td_druglib.h"
#include "td_order.h"
#include "td_rules.h"
#include "tdtest.h"

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return strdup(buf);
}

static int has_finding(const td_rule_result_t *r, const char *rule, const char *ref)
{
    for (unsigned i = 0; i < r->n_findings; i++)
        if (!strcmp(r->findings[i].rule_id, rule) && (!ref || !strcmp(r->findings[i].ref, ref))) return 1;
    return 0;
}

static td_druglib_t lib;

static void eval_file(const char *path, td_order_t *o, td_rule_result_t *r)
{
    const char *err;
    char *t = slurp(path);
    int rc = td_order_parse(t, o, &err);
    if (rc) printf("parse %s: %s\n", path, err);
    CHECK(rc == 0);
    td_rules_eval(&lib, o, r);
    free(t);
}

static int lib_parse_snippet(const char *body, char *err, size_t n)
{
    static td_druglib_t l2;
    char text[2048];
    snprintf(text, sizeof(text),
             "[library]\nversion = t\n[source S1]\ntitle = t\nurl = u\nversion = v\naccessed = 2026-11-29\n"
             "[diluent SWFI]\nname = w\n%s", body);
    return td_druglib_parse(text, &l2, err, n);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *libpath = argc > 1 ? argv[1] : "data/druglib.txt";
    char err[200];
    char *text = slurp(libpath);
    int rc = td_druglib_parse(text, &lib, err, sizeof(err));
    if (rc) printf("druglib: %s\n", err);
    CHECK(rc == 0);
    free(text);
    CHECK(lib.n_products == 2 && lib.n_sources == 1);
    const td_product_t *cef = td_druglib_product(&lib, "CEFTRIAXONE-1G");
    CHECK(cef && !cef->synthetic && cef->max_daily_dose_mg.value == 4000);
    CHECK(cef && !strcmp(cef->max_daily_dose_mg.ref, "S1:DOSAGE-ADULTS-total-daily-dose"));
    const td_product_t *tfa = td_druglib_product(&lib, "TEST-FLUID-A");
    CHECK(tfa && tfa->synthetic == 1);

    td_order_t o; td_rule_result_t r;

    /* normal order passes, with a stable hash */
    eval_file("data/orders/normal_ceftriaxone_iv.txt", &o, &r);
    CHECK(r.verdict == TD_VERDICT_PASS && r.n_findings == 0);
    CHECK(r.order_hash == td_order_hash(&o) && r.order_hash != 0);

    /* F1 (order form): INFANT, lidocaine diluent for IV -> ONLY RULE-006, citing the label's lidocaine
     * warning (fails on the diluent, not on age) */
    eval_file("data/orders/f1_lidocaine_iv.txt", &o, &r);
    CHECK(o.population == TD_POP_PEDIATRIC && o.age_days == 120 && o.weight_g == 6000);
    CHECK(r.verdict == TD_VERDICT_FAIL && r.n_findings == 1);
    CHECK(has_finding(&r, TD_RULE_DIL_FORBIDDEN, "S1:WARNINGS-Lidocaine"));
    /* the same infant order with 0.9% NaCl passes: the lidocaine is the only problem */
    td_strlcpy(o.diluent_id, "NACL-0.9", TD_ID_LEN);
    td_rules_eval(&lib, &o, &r);
    CHECK(r.verdict == TD_VERDICT_PASS);

    /* lidocaine is acceptable for IM (label IM table) */
    eval_file("data/orders/f1_lidocaine_iv.txt", &o, &r);
    o.route = TD_ROUTE_IM; o.final_volume_ul = 1200;
    td_rules_eval(&lib, &o, &r);
    CHECK(r.verdict == TD_VERDICT_PASS);

    /* ---- paediatric scope ---- */
    eval_file("data/orders/f1_lidocaine_iv.txt", &o, &r);
    td_strlcpy(o.diluent_id, "NACL-0.9", TD_ID_LEN);
    /* RULE-012 boundary: 100 mg/kg x 6.000 kg = 600 mg passes, 601 mg fails (volume keeps conc <= 40 mg/mL) */
    o.final_volume_ul = 20000;
    o.dose_mg = 600; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.dose_mg = 601; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_DOSE_PER_KG, "S1:DOSAGE-PEDIATRIC-meningitis-100-mg-per-kg"));
    /* RULE-008 paediatric cap 4 g (heavy child: 50 kg, 100 mg/kg would allow 5 g) */
    o.weight_g = 50000; o.final_volume_ul = 200000;
    o.dose_mg = 4000; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.dose_mg = 4001; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_DOSE, "S1:DOSAGE-PEDIATRIC-meningitis-max-4-grams"));
    /* RULE-011: weight and age required; prematurity required while PMA < 41 weeks is possible */
    eval_file("data/orders/f1_lidocaine_iv.txt", &o, &r);
    td_strlcpy(o.diluent_id, "NACL-0.9", TD_ID_LEN);
    o.weight_g = 0; o.age_days = TD_AGE_UNKNOWN; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 2 && has_finding(&r, TD_RULE_PATIENT_DATA, "POLICY:required-patient-data"));
    eval_file("data/orders/f1_lidocaine_iv.txt", &o, &r);
    td_strlcpy(o.diluent_id, "NACL-0.9", TD_ID_LEN);
    o.premature = TD_TRI_UNKNOWN; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_PATIENT_DATA, NULL));          /* 120 d < 287 d */
    o.age_days = 287; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS); /* >= 41 weeks old */
    /* RULE-014: ex-premature infant (GA 30 w) at 70 days: PMA 40w0d < 41 w -> contraindicated; at 77 days 41w0d passes */
    o.age_days = 70; o.premature = TD_TRI_YES; o.gestational_age_weeks = 30; o.weight_g = 3000; o.dose_mg = 300;
    td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_PREMATURE, "S1:CONTRAINDICATIONS-Premature-neonates"));
    o.age_days = 77; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.gestational_age_weeks = 0; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_PATIENT_DATA, NULL));

    /* ---- neonatal scope ---- */
    /* RULE-016: neonate requiring calcium-containing IV solutions -> ONLY RULE-016 */
    eval_file("data/orders/neonate_calcium_iv.txt", &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_NEO_CALCIUM, "S1:CONTRAINDICATIONS-Neonates-calcium-IV"));
    /* also by route IM (the contraindication is stated for the patient, not the route) */
    /* IM: blocked by a conservative TrueDraw POLICY (not label text), and the finding says so */
    o.route = TD_ROUTE_IM; o.final_volume_ul = 1000; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_NEO_CALCIUM, "POLICY:neonate-calcium-IM-caution"));
    CHECK(strstr(r.findings[0].msg, "no reported IM-Ca interaction") && strstr(r.findings[0].msg, "caution"));
    /* same neonate not requiring calcium IV passes */
    eval_file("data/orders/neonate_calcium_iv.txt", &o, &r);
    o.requires_calcium_iv = TD_TRI_NO; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    /* unknown calcium / bilirubin status in a neonate is UNABLE_TO_DETERMINE, never "no" */
    o.requires_calcium_iv = TD_TRI_UNKNOWN; o.hyperbilirubinemic = TD_TRI_UNKNOWN; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 2 && has_finding(&r, TD_RULE_PATIENT_DATA, NULL));
    /* RULE-015 hyperbilirubinemic neonate */
    o.requires_calcium_iv = TD_TRI_NO; o.hyperbilirubinemic = TD_TRI_YES; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_HYPERBILI, "S1:CONTRAINDICATIONS-Hyperbilirubinemic"));
    /* RULE-014 premature neonate: GA 34 w + 10 d = 35w3d */
    o.hyperbilirubinemic = TD_TRI_NO; o.premature = TD_TRI_YES; o.gestational_age_weeks = 34; td_rules_eval(&lib, &o, &r);
    CHECK(r.n_findings == 1 && has_finding(&r, TD_RULE_PREMATURE, NULL));
    /* RULE-013: neonate definition (<= 28 days) both ways */
    eval_file("data/orders/neonate_calcium_iv.txt", &o, &r);
    o.requires_calcium_iv = TD_TRI_NO;
    o.age_days = 28; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.age_days = 29; td_rules_eval(&lib, &o, &r);
    CHECK(has_finding(&r, TD_RULE_NEONATE_AGE, "S1:CONTRAINDICATIONS-Neonates-calcium-IV"));
    o.age_days = 10; o.population = TD_POP_PEDIATRIC; o.requires_calcium_iv = TD_TRI_YES; td_rules_eval(&lib, &o, &r);
    CHECK(has_finding(&r, TD_RULE_NEONATE_AGE, NULL) && has_finding(&r, TD_RULE_NEO_CALCIUM, NULL)); /* age decides "neonate" */

    /* F2: 10x dose -> RULE-008 (max daily dose) and RULE-010 (concentration) */
    eval_file("data/orders/f2_tenfold.txt", &o, &r);
    CHECK(r.verdict == TD_VERDICT_FAIL);
    CHECK(has_finding(&r, TD_RULE_DOSE, "S1:DOSAGE-ADULTS-total-daily-dose"));
    CHECK(has_finding(&r, TD_RULE_CONC, "S1:DIRECTIONS-IV-infusion-10-to-40-mg-per-mL"));

    /* calcium-containing diluent for IV */
    eval_file("data/orders/normal_ceftriaxone_iv.txt", &o, &r);
    td_strlcpy(o.diluent_id, "RINGER", TD_ID_LEN);
    td_rules_eval(&lib, &o, &r);
    CHECK(has_finding(&r, TD_RULE_DIL_FORBIDDEN, "S1:Interaction-with-Calcium"));

    /* concentration boundary: 1000 mg in 25 mL = 40.000 mg/mL passes; 24.999 mL fails */
    eval_file("data/orders/normal_ceftriaxone_iv.txt", &o, &r);
    o.final_volume_ul = 25000; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.final_volume_ul = 24999; td_rules_eval(&lib, &o, &r); CHECK(has_finding(&r, TD_RULE_CONC, NULL));
    /* dose boundary: 4000 passes RULE-008, 4001 fails */
    o.final_volume_ul = 200000; o.dose_mg = 4000; td_rules_eval(&lib, &o, &r); CHECK(r.verdict == TD_VERDICT_PASS);
    o.dose_mg = 4001; td_rules_eval(&lib, &o, &r); CHECK(has_finding(&r, TD_RULE_DOSE, NULL));

    /* pharmacist gate, scope, unknowns, multiple findings reported together */
    eval_file("data/orders/normal_ceftriaxone_iv.txt", &o, &r);
    o.approved_by[0] = 0; o.population = TD_POP_UNKNOWN; o.dose_mg = 0;
    td_strlcpy(o.diluent_id, "MYSTERY", TD_ID_LEN);
    td_rules_eval(&lib, &o, &r);
    CHECK(has_finding(&r, TD_RULE_APPROVAL, NULL) && has_finding(&r, TD_RULE_POPULATION, "POLICY:library-scope"));
    CHECK(has_finding(&r, TD_RULE_DILUENT_KNOWN, NULL) && has_finding(&r, TD_RULE_DIL_ALLOWED, NULL));
    CHECK(has_finding(&r, TD_RULE_DOSE, NULL) && r.n_findings >= 5);
    td_strlcpy(o.product_id, "WARFARIN-5MG", TD_ID_LEN);
    td_rules_eval(&lib, &o, &r);
    CHECK(has_finding(&r, TD_RULE_PRODUCT, NULL));

    /* order parser rejects malformed input */
    const char *e;
    CHECK(td_order_parse("order_id = X\nbogus = 1\n", &o, &e) == -1);
    CHECK(td_order_parse("order_id = X\norder_id = Y\n", &o, &e) == -1);
    CHECK(td_order_parse("order_id = X\npatient_ref=P\npopulation=adult\nroute=IV\nproduct_id=A\ndiluent_id=B\n"
                         "dose_mg=1.5\nfinal_volume_ul=1\n", &o, &e) == -1);
    CHECK(td_order_parse("order_id = X\n", &o, &e) == -1);     /* missing keys */
    /* hash changes with any field */
    eval_file("data/orders/normal_ceftriaxone_iv.txt", &o, &r);
    uint64_t h = td_order_hash(&o);
    o.dose_mg++; CHECK(td_order_hash(&o) != h);
    o.dose_mg--; o.requires_calcium_iv = TD_TRI_YES; CHECK(td_order_hash(&o) != h);
    /* patient-fact parsing */
    CHECK(td_order_parse("order_id=X\npatient_ref=P\npopulation=neonate\nroute=IV\nproduct_id=A\ndiluent_id=B\n"
                         "dose_mg=1\nfinal_volume_ul=1\npremature=maybe\n", &o, &e) == -1);
    CHECK(td_order_parse("order_id=X\npatient_ref=P\npopulation=neonate\nroute=IV\nproduct_id=A\ndiluent_id=B\n"
                         "dose_mg=1\nfinal_volume_ul=1\nweight_g=-5\n", &o, &e) == -1);
    /* a library claiming neonatal scope without the neonate rules does not load */
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1 @S1:a\nroutes = IV @S1:b\n"
                            "population = neonate @S1:c\nmax_daily_dose_mg = 5 @S1:d\niv.diluents = SWFI @S1:e\n"
                            "pediatric.max_dose_mg_per_kg = 1 @S1:f\npediatric.max_daily_dose_mg = 1 @S1:g\n",
                            err, sizeof(err)) == -1 && strstr(err, "neonate"));

    /* provenance enforcement in the library loader */
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1\n", err, sizeof(err)) == -1
          && strstr(err, "missing @source"));
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1 @SYNTHETIC\n", err, sizeof(err)) == -1
          && strstr(err, "SYNTHETIC reference in a real-drug"));
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1 @S9:x\n", err, sizeof(err)) == -1
          && strstr(err, "undeclared source"));
    CHECK(lib_parse_snippet("[product P]\nkind = synthetic\nreview = U\nstrength_mg = 1 @S1:x\n", err, sizeof(err)) == -1);
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1 @S1:a\nroutes = IV @S1:b\n"
                            "population = adult @POLICY:c\nmax_daily_dose_mg = 5 @S1:d\niv.diluents = NOPE @S1:e\n",
                            err, sizeof(err)) == -1 && strstr(err, "unknown diluent"));
    CHECK(lib_parse_snippet("[product P]\nkind = drug\nreview = U\nstrength_mg = 1 @S1:a\nroutes = IV @S1:b\n"
                            "population = adult @POLICY:c\nmax_daily_dose_mg = 5 @S1:d\niv.diluents = SWFI @S1:e\n",
                            err, sizeof(err)) == 0);

    TEST_MAIN_END("test_rules");
}
