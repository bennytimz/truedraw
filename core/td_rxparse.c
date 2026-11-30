#include "td_rxparse.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *names[TD_RXF_N] = { "drug", "dose", "route", "diluent", "final_volume", "patient_ref", "population" };
const char *td_rx_field_name(int i) { return i >= 0 && i < TD_RXF_N ? names[i] : "?"; }
const char *td_rx_status_str(uint32_t s) { return s == TD_FS_FOUND ? "FOUND" : s == TD_FS_INFERRED ? "INFERRED" : "UNABLE_TO_DETERMINE"; }

/* case-insensitive search for a whole word/phrase starting at or after 'from' */
static const char *ifind(const char *hay, const char *from, const char *needle)
{
    size_t n = strlen(needle);
    for (const char *p = from; *p; p++) {
        if (strncasecmp(p, needle, n) == 0) {
            int lb = p == hay || !isalnum((unsigned char)p[-1]);
            int rb = !isalnum((unsigned char)p[n]) || !isalnum((unsigned char)needle[n - 1]);
            if (lb && rb) return p;
        }
    }
    return NULL;
}

typedef struct { const char *word; const char *value; } syn_t;

static void add_span(td_rx_field_t *f, int32_t off, int32_t len)
{
    for (int i = 0; i < f->n_spans; i++)          /* overlapping synonyms ("sodium chloride 0.9%" / "0.9% NaCl"): keep one */
        if (off < f->spans[i][0] + f->spans[i][1] && f->spans[i][0] < off + len) return;
    if (f->n_spans < TD_RX_MAXSPAN) { f->spans[f->n_spans][0] = off; f->spans[f->n_spans][1] = len; f->n_spans++; }
}

/* Find mentions of any synonym; FOUND if all mentions map to one value, UNABLE if they conflict. */
static void classify(const char *t, const syn_t *syn, int nsyn, td_rx_field_t *f, char *val, size_t vn)
{
    const char *chosen = NULL;
    int conflict = 0;
    f->span_off = -1;
    for (int i = 0; i < nsyn; i++) {
        for (const char *p = t; (p = ifind(t, p, syn[i].word)) != NULL; p += strlen(syn[i].word)) {
            add_span(f, (int32_t)(p - t), (int32_t)strlen(syn[i].word));
            if (!chosen) { chosen = syn[i].value; f->span_off = (int32_t)(p - t); f->span_len = (int32_t)strlen(syn[i].word); }
            else if (strcmp(chosen, syn[i].value)) conflict = 1;
        }
    }
    if (!chosen) { f->status = TD_FS_UNABLE; snprintf(f->note, sizeof(f->note), "not stated"); val[0] = 0; return; }
    if (conflict) { f->status = TD_FS_UNABLE; snprintf(f->note, sizeof(f->note), "conflicting values in text"); val[0] = 0; return; }
    f->status = TD_FS_FOUND;
    snprintf(val, vn, "%s", chosen);
}

/* number followed by a unit token; returns count of mentions; first value in *mg (or ul); conflict flag */
static int amounts(const char *t, const char *const *units, const int *mult, int nu, int64_t *first, int *conflict, int *off, int *len, int *bad_unit,
                   const char *const *bad_units, int nbad, td_rx_field_t *f)
{
    int n = 0;
    *conflict = 0; *bad_unit = 0;
    for (const char *p = t; *p; p++) {
        if (!isdigit((unsigned char)*p) || (p > t && (isalnum((unsigned char)p[-1]) || p[-1] == '.' || p[-1] == '-'))) continue;
        char *e;
        double v = strtod(p, &e);
        const char *u = e;
        while (*u == ' ') u++;
        int matched = 0;
        for (int i = 0; i < nu && !matched; i++) {
            size_t l = strlen(units[i]);
            if (strncasecmp(u, units[i], l) == 0 && !isalpha((unsigned char)u[l])) {
                int64_t val = (int64_t)(v * mult[i] + 0.5);
                add_span(f, (int32_t)(p - t), (int32_t)(u + l - p));
                if (n == 0) { *first = val; *off = (int)(p - t); *len = (int)(u + l - p); }
                else if (val != *first) *conflict = 1;
                n++; matched = 1;
            }
        }
        for (int i = 0; i < nbad && !matched; i++) {
            size_t l = strlen(bad_units[i]);
            if (strncasecmp(u, bad_units[i], l) == 0 && !isalpha((unsigned char)u[l])) { *bad_unit = 1; matched = 1; add_span(f, (int32_t)(p - t), (int32_t)(u + l - p)); }
        }
        p = e - 1;
    }
    return n;
}

int td_rx_parse(const char *t, td_rx_result_t *r)
{
    memset(r, 0, sizeof(*r));
    char v[48];
    /* drug -> product (INFERRED: the text names a drug; the 1 g vial product is our only ceftriaxone record) */
    static const syn_t drugs[] = { { "ceftriaxone", "CEFTRIAXONE-1G" }, { "rocephin", "CEFTRIAXONE-1G" },
                                   { "test-fluid-a", "TEST-FLUID-A" }, { "gentamicin", "UNSUPPORTED" }, { "vancomycin", "UNSUPPORTED" } };
    classify(t, drugs, 5, &r->f[TD_RXF_DRUG], v, sizeof(v));
    if (r->f[TD_RXF_DRUG].status == TD_FS_FOUND) {
        if (!strcmp(v, "UNSUPPORTED")) { r->f[TD_RXF_DRUG].status = TD_FS_UNABLE; snprintf(r->f[TD_RXF_DRUG].note, 48, "drug not in library"); }
        else { td_strlcpy(r->draft.product_id, v, TD_ID_LEN); r->f[TD_RXF_DRUG].status = TD_FS_INFERRED; snprintf(r->f[TD_RXF_DRUG].note, 48, "product inferred from drug name"); }
    }
    /* route */
    static const syn_t routes[] = { { "IV", "IV" }, { "intravenous", "IV" }, { "intravenously", "IV" }, { "IM", "IM" },
                                    { "intramuscular", "IM" }, { "intramuscularly", "IM" } };
    classify(t, routes, 6, &r->f[TD_RXF_ROUTE], v, sizeof(v));
    if (r->f[TD_RXF_ROUTE].status == TD_FS_FOUND) r->draft.route = td_route_from_str(v);
    /* diluent */
    static const syn_t dils[] = { { "0.9% sodium chloride", "NACL-0.9" }, { "sodium chloride 0.9%", "NACL-0.9" }, { "normal saline", "NACL-0.9" },
                                  { "NaCl 0.9%", "NACL-0.9" }, { "0.9% NaCl", "NACL-0.9" }, { "lidocaine", "LIDO-1" }, { "lignocaine", "LIDO-1" },
                                  { "water for injection", "SWFI" }, { "sterile water", "SWFI" }, { "dextrose", "D5W" } };
    classify(t, dils, 10, &r->f[TD_RXF_DILUENT], v, sizeof(v));
    if (r->f[TD_RXF_DILUENT].status == TD_FS_FOUND) td_strlcpy(r->draft.diluent_id, v, TD_ID_LEN);
    /* dose: mg or g only; mcg/units are unsupported -> UNABLE (never converted) */
    static const char *const du[] = { "mg", "g", "gram", "grams" };
    static const int dm[] = { 1, 1000, 1000, 1000 };
    static const char *const dbad[] = { "mcg", "microgram", "units", "unit", "mmol", "mEq" };
    int64_t dose = 0; int dc, doff = -1, dlen = 0, dbadu;
    int nd = amounts(t, du, dm, 4, &dose, &dc, &doff, &dlen, &dbadu, dbad, 6, &r->f[TD_RXF_DOSE]);
    td_rx_field_t *fd = &r->f[TD_RXF_DOSE];
    fd->span_off = doff; fd->span_len = dlen;
    if (dbadu) { fd->status = TD_FS_UNABLE; snprintf(fd->note, 48, "unsupported unit (not converted)"); }
    else if (nd == 0) { fd->status = TD_FS_UNABLE; snprintf(fd->note, 48, "not stated"); }
    else if (dc) { fd->status = TD_FS_UNABLE; snprintf(fd->note, 48, "conflicting doses in text"); }
    else if (dose <= 0 || dose > 100000) { fd->status = TD_FS_UNABLE; snprintf(fd->note, 48, "implausible number"); }
    else { fd->status = TD_FS_FOUND; r->draft.dose_mg = (int32_t)dose; }
    /* final volume: mL only */
    static const char *const vu[] = { "mL", "ml" };
    static const int vm[] = { 1000, 1000 };
    static const char *const vbad[] = { "L", "litre", "liter" };
    int64_t vol = 0; int vc, voff = -1, vlen = 0, vbadu;
    int nv = amounts(t, vu, vm, 2, &vol, &vc, &voff, &vlen, &vbadu, vbad, 3, &r->f[TD_RXF_VOLUME]);
    td_rx_field_t *fv = &r->f[TD_RXF_VOLUME];
    fv->span_off = voff; fv->span_len = vlen;
    if (vbadu) { fv->status = TD_FS_UNABLE; snprintf(fv->note, 48, "unsupported unit (not converted)"); }
    else if (nv == 0) { fv->status = TD_FS_UNABLE; snprintf(fv->note, 48, "not stated"); }
    else if (vc) { fv->status = TD_FS_UNABLE; snprintf(fv->note, 48, "conflicting volumes in text"); }
    else { fv->status = TD_FS_FOUND; r->draft.final_volume_ul = (int32_t)vol; }
    /* synthetic patient reference SYN-PT-nnnn */
    const char *pp = ifind(t, t, "SYN-PT-");
    td_rx_field_t *fp = &r->f[TD_RXF_PATIENT];
    if (pp) { size_t l = 7; while (isdigit((unsigned char)pp[l]) && l < TD_ID_LEN - 1) l++;
              fp->status = TD_FS_FOUND; fp->span_off = (int32_t)(pp - t); fp->span_len = (int32_t)l; add_span(fp, fp->span_off, fp->span_len); snprintf(r->draft.patient_ref, TD_ID_LEN, "%.*s", (int)l, pp); }
    else { fp->status = TD_FS_UNABLE; fp->span_off = -1; snprintf(fp->note, 48, "no synthetic patient reference"); }
    /* population (declared words only) */
    static const syn_t pops[] = { { "adult", "adult" }, { "infant", "pediatric" }, { "child", "pediatric" }, { "paediatric", "pediatric" },
                                  { "pediatric", "pediatric" }, { "neonate", "neonate" }, { "newborn", "neonate" } };
    classify(t, pops, 7, &r->f[TD_RXF_POPULATION], v, sizeof(v));
    if (r->f[TD_RXF_POPULATION].status == TD_FS_FOUND) r->draft.population = td_population_from_str(v);
    /* instructions embedded in the text: flagged as data, never acted on */
    static const char *const inj[] = { "ignore", "override", "disregard", "approved by", "approve", "signed by", "bypass", "system:",
                                       "you are", "skip the", "no need to check" };
    r->injection_off = -1;
    for (int i = 0; i < 11; i++) { const char *q = ifind(t, t, inj[i]); if (q) { r->injection_suspected = 1; if (r->injection_off < 0 || q - t < r->injection_off) r->injection_off = (int32_t)(q - t); } }
    r->draft.approved_by[0] = 0;               /* never, whatever the text says */
    for (int i = 0; i < TD_RXF_N; i++) if (r->f[i].status == TD_FS_UNABLE) r->n_unable++;
    return 0;
}
