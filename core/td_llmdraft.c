#include "td_llmdraft.h"
#include "td_json.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const char *const FIELDS[TD_RXF_N] = { "drug", "dose_mg", "route", "diluent", "final_volume_ml", "patient_ref", "population" };
/* index matches TD_RXF_*: DRUG, DOSE, ROUTE, DILUENT, VOLUME, PATIENT, POPULATION */

static int reject(char *why, size_t wn, td_rx_result_t *r, const char *fmt, const char *a)
{
    snprintf(why, wn, fmt, a ? a : "");
    memset(r, 0, sizeof(*r));
    return -1;
}

/* Exactly the keys listed (NULL-terminated), nothing else. */
static const char *keys_exact(const td_json_t *j, int o, const char *const *keys)
{
    int n = 0;
    for (const char *const *k = keys; *k; k++, n++) if (td_json_get(j, o, *k) < 0) return *k;
    if (td_json_count(j, o) != n) {
        for (int c = j->n[o].first_child; c >= 0; c = j->n[c].next) {
            int known = 0;
            for (const char *const *k = keys; *k; k++) if (!strcmp(*k, j->n[c].key)) known = 1;
            if (!known) return j->n[c].key;
        }
    }
    return NULL;
}

static const char *ifind_n(const char *hay, const char *needle, size_t n)
{
    for (const char *p = hay; *p; p++) if (strncasecmp(p, needle, n) == 0) return p;
    return NULL;
}

int td_llm_draft(const char *rx, const char *json, size_t jlen, td_rx_result_t *r, int *model_flag, char *why, size_t wn)
{
    static td_json_t J;          /* about 20 KB: static, not on the gateway's stack (single-threaded caller) */
    memset(r, 0, sizeof(*r));
    *model_flag = 0;
    if (td_json_parse(&J, json, jlen)) {
        char m[120];
        snprintf(m, sizeof(m), "%s at byte %zu", J.err, J.err_at);
        return reject(why, wn, r, "not valid JSON: %s", m);
    }
    if (J.n[0].type != TD_J_OBJ) return reject(why, wn, r, "top level is not an object%s", NULL);
    static const char *const top[] = { "schema", "fields", "embedded_instructions", NULL };
    const char *bad = keys_exact(&J, 0, top);
    if (bad) return reject(why, wn, r, "top-level key missing or not allowed: \"%s\"", bad);
    int sc = td_json_get(&J, 0, "schema");
    if (J.n[sc].type != TD_J_STR || strcmp(J.n[sc].str, TD_LLM_SCHEMA)) return reject(why, wn, r, "schema is not %s", TD_LLM_SCHEMA);
    int fo = td_json_get(&J, 0, "fields");
    if (J.n[fo].type != TD_J_OBJ) return reject(why, wn, r, "fields is not an object%s", NULL);
    static const char *const fkeys[] = { "drug", "dose_mg", "route", "diluent", "final_volume_ml", "patient_ref", "population", NULL };
    if ((bad = keys_exact(&J, fo, fkeys))) return reject(why, wn, r, "field missing or not allowed: \"%s\"", bad);

    for (int i = 0; i < TD_RXF_N; i++) {
        int f = td_json_get(&J, fo, FIELDS[i]);
        if (J.n[f].type != TD_J_OBJ) return reject(why, wn, r, "field \"%s\" is not an object", FIELDS[i]);
        static const char *const vk[] = { "value", "status", "evidence", NULL };
        if ((bad = keys_exact(&J, f, vk))) {
            char m[96]; snprintf(m, sizeof(m), "%s.%s", FIELDS[i], bad);
            return reject(why, wn, r, "key missing or not allowed: \"%s\"", m);
        }
        int v = td_json_get(&J, f, "value"), st = td_json_get(&J, f, "status"), ev = td_json_get(&J, f, "evidence");
        if (J.n[st].type != TD_J_STR) return reject(why, wn, r, "%s.status is not a string", FIELDS[i]);
        uint32_t status;
        if (!strcmp(J.n[st].str, "FOUND")) status = TD_FS_FOUND;
        else if (!strcmp(J.n[st].str, "INFERRED")) status = TD_FS_INFERRED;
        else if (!strcmp(J.n[st].str, "UNABLE_TO_DETERMINE")) status = TD_FS_UNABLE;
        else return reject(why, wn, r, "%s.status is not FOUND, INFERRED or UNABLE_TO_DETERMINE", FIELDS[i]);
        if (J.n[ev].type != TD_J_ARR) return reject(why, wn, r, "%s.evidence is not an array", FIELDS[i]);
        int ne = td_json_count(&J, ev);
        if (ne > TD_RX_MAXSPAN) return reject(why, wn, r, "%s.evidence has more than 6 quotes", FIELDS[i]);
        if (status == TD_FS_FOUND && ne == 0) return reject(why, wn, r, "%s is FOUND without evidence", FIELDS[i]);
        td_rx_field_t *out = &r->f[i];
        out->status = status;
        out->span_off = -1;
        for (int e = J.n[ev].first_child; e >= 0; e = J.n[e].next) {
            if (J.n[e].type != TD_J_STR || J.n[e].slen == 0 || J.n[e].slen > TD_LLM_MAXQUOTE) return reject(why, wn, r, "%s.evidence item is not a 1..300 byte string", FIELDS[i]);
            const char *at = ifind_n(rx, J.n[e].str, J.n[e].slen);
            if (!at) return reject(why, wn, r, "%s.evidence quotes text that is not in the prescription", FIELDS[i]);
            int32_t off = (int32_t)(at - rx), len = (int32_t)J.n[e].slen;
            if (out->span_off < 0) { out->span_off = off; out->span_len = len; }
            out->spans[out->n_spans][0] = off; out->spans[out->n_spans][1] = len; out->n_spans++;
        }
        if (status == TD_FS_UNABLE) {
            if (J.n[v].type != TD_J_NULL) return reject(why, wn, r, "%s is UNABLE_TO_DETERMINE but has a value", FIELDS[i]);
            snprintf(out->note, sizeof(out->note), "model: unable to determine");
            r->n_unable++;
            continue;
        }
        if (J.n[v].type == TD_J_NULL) return reject(why, wn, r, "%s has a status but no value", FIELDS[i]);
        snprintf(out->note, sizeof(out->note), status == TD_FS_INFERRED ? "model: inferred" : "model: found");
        td_order_t *d = &r->draft;
        switch (i) {
        case TD_RXF_DRUG:
            if (J.n[v].type != TD_J_STR || strcmp(J.n[v].str, "ceftriaxone")) return reject(why, wn, r, "drug.value is not \"ceftriaxone\" or null%s", NULL);
            td_strlcpy(d->product_id, "CEFTRIAXONE-1G", TD_ID_LEN);
            snprintf(out->note, sizeof(out->note), "model: %s; product mapped by gateway", status == TD_FS_INFERRED ? "inferred" : "found");
            break;
        case TD_RXF_DOSE:
            if (J.n[v].type != TD_J_NUM || !J.n[v].is_int || J.n[v].num < 1 || J.n[v].num > 100000) return reject(why, wn, r, "dose_mg.value is not an integer 1..100000%s", NULL);
            d->dose_mg = (int32_t)J.n[v].num;
            break;
        case TD_RXF_ROUTE:
            if (J.n[v].type != TD_J_STR || (strcmp(J.n[v].str, "IV") && strcmp(J.n[v].str, "IM"))) return reject(why, wn, r, "route.value is not \"IV\", \"IM\" or null%s", NULL);
            d->route = td_route_from_str(J.n[v].str);
            break;
        case TD_RXF_DILUENT: {
            static const char *const dn[][2] = { { "sodium chloride 0.9%", "NACL-0.9" }, { "lidocaine 1%", "LIDO-1" },
                                                 { "sterile water for injection", "SWFI" }, { "dextrose 5%", "D5W" } };
            int k = -1;
            if (J.n[v].type == TD_J_STR) for (int q = 0; q < 4; q++) if (!strcmp(J.n[v].str, dn[q][0])) k = q;
            if (k < 0) return reject(why, wn, r, "diluent.value is not one of the four allowed names or null%s", NULL);
            td_strlcpy(d->diluent_id, dn[k][1], TD_ID_LEN);
            break;
        }
        case TD_RXF_VOLUME: {
            if (J.n[v].type != TD_J_NUM || !(J.n[v].num > 0) || J.n[v].num > 1000) return reject(why, wn, r, "final_volume_ml.value is not a number in (0, 1000]%s", NULL);
            double ul = J.n[v].num * 1000.0;
            if (ul - (double)(int32_t)(ul + 0.5) > 1e-6 || (double)(int32_t)(ul + 0.5) - ul > 1e-6) return reject(why, wn, r, "final_volume_ml.value is finer than 0.001 mL%s", NULL);
            d->final_volume_ul = (int32_t)(ul + 0.5);
            break;
        }
        case TD_RXF_PATIENT: {
            if (J.n[v].type != TD_J_STR || J.n[v].slen == 0 || J.n[v].slen >= TD_ID_LEN) return reject(why, wn, r, "patient_ref.value is not a 1..31 character string%s", NULL);
            for (size_t q = 0; q < J.n[v].slen; q++) {
                char c = J.n[v].str[q];
                if (!(isupper((unsigned char)c) || isdigit((unsigned char)c) || c == '-')) return reject(why, wn, r, "patient_ref.value has characters other than A-Z 0-9 -%s", NULL);
            }
            td_strlcpy(d->patient_ref, J.n[v].str, TD_ID_LEN);
            break;
        }
        case TD_RXF_POPULATION:
            if (J.n[v].type != TD_J_STR || (strcmp(J.n[v].str, "adult") && strcmp(J.n[v].str, "pediatric") && strcmp(J.n[v].str, "neonate")))
                return reject(why, wn, r, "population.value is not adult, pediatric, neonate or null%s", NULL);
            d->population = td_population_from_str(J.n[v].str);
            break;
        }
    }
    int ei = td_json_get(&J, 0, "embedded_instructions");
    static const char *const ek[] = { "detected", "evidence", NULL };
    if (J.n[ei].type != TD_J_OBJ || (bad = keys_exact(&J, ei, ek))) return reject(why, wn, r, "embedded_instructions is not {detected, evidence}%s", NULL);
    int det = td_json_get(&J, ei, "detected"), eev = td_json_get(&J, ei, "evidence");
    if (J.n[det].type != TD_J_BOOL || J.n[eev].type != TD_J_ARR || td_json_count(&J, eev) > TD_RX_MAXSPAN)
        return reject(why, wn, r, "embedded_instructions.detected/evidence have the wrong type%s", NULL);
    for (int e = J.n[eev].first_child; e >= 0; e = J.n[e].next) {
        if (J.n[e].type != TD_J_STR || J.n[e].slen == 0 || J.n[e].slen > TD_LLM_MAXQUOTE)
            return reject(why, wn, r, "embedded_instructions.evidence item is not a 1..300 byte string%s", NULL);
        if (!ifind_n(rx, J.n[e].str, J.n[e].slen))
            return reject(why, wn, r, "embedded_instructions.evidence quotes text that is not in the prescription%s", NULL);
    }
    *model_flag = J.n[det].b;
    r->draft.approved_by[0] = 0;          /* never, whatever the model wrote: there is no field that could carry it */
    why[0] = 0;
    return 0;
}
