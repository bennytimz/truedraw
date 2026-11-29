#define _POSIX_C_SOURCE 200809L
#include "td_druglib.h"

#include <ctype.h>
#include <errno.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { SEC_NONE, SEC_SOURCE, SEC_DILUENT, SEC_PRODUCT, SEC_LIBRARY } sec_t;

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static int fail(char *err, size_t n, int line, const char *fmt, ...)
{
    char m[160];
    va_list ap;
    va_start(ap, fmt); vsnprintf(m, sizeof(m), fmt, ap); va_end(ap);
    snprintf(err, n, "line %d: %s", line, m);
    return -1;
}

/* Validate a provenance reference against the library's declared sources and product kind. */
static const char *check_ref(const td_druglib_t *lib, const td_product_t *p, const char *ref)
{
    if (!*ref) return "missing @source reference";
    if (!strcmp(ref, "SYNTHETIC"))
        return p->synthetic ? NULL : "SYNTHETIC reference in a real-drug product";
    if (p->synthetic && strncmp(ref, "POLICY:", 7) != 0)
        return "synthetic product may only cite SYNTHETIC or POLICY";
    const char *colon = strchr(ref, ':');
    if (!colon || colon == ref || colon[1] == 0) return "reference must be SRC:anchor";
    if (!strncmp(ref, "POLICY:", 7)) return NULL;
    char sid[8];
    size_t l = (size_t)(colon - ref);
    if (l >= sizeof(sid)) return "source id too long";
    memcpy(sid, ref, l); sid[l] = 0;
    return td_druglib_source(lib, sid) ? NULL : "reference to undeclared source";
}

/* Split "value @REF" -> value, ref (ref may be empty). */
static void split_ref(char *v, char **val, char **ref)
{
    *ref = "";
    char *at = NULL;
    for (char *s = v; *s; s++)
        if (*s == '@' && s > v && isspace((unsigned char)s[-1])) at = s;
    if (at) { *at = 0; *ref = trim(at + 1); }
    *val = trim(v);
}

static int parse_int(const char *s, int32_t *out)
{
    if (!strcmp(s, "yes")) { *out = 1; return 0; }   /* boolean facts: yes/no */
    if (!strcmp(s, "no"))  { *out = 0; return 0; }
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end || v < 0 || v > 100000000L) return -1;
    *out = (int32_t)v;
    return 0;
}

static int parse_list(const td_druglib_t *lib, const td_product_t *p, char *val, const char *trailer,
                      td_item_t *items, int *n, char *err, size_t en, int line)
{
    char *save = NULL;
    *n = 0;
    for (char *it = strtok_r(val, ",", &save); it; it = strtok_r(NULL, ",", &save)) {
        it = trim(it);
        if (!*it) continue;
        if (*n >= TD_MAX_LIST) return fail(err, en, line, "list too long");
        char *at = strchr(it, '@');
        const char *ref = trailer;
        if (at) { *at = 0; ref = trim(at + 1); it = trim(it); }
        const char *why = check_ref(lib, p, ref);
        if (why) return fail(err, en, line, "item %s: %s", it, why);
        if (!td_druglib_diluent(lib, it)) return fail(err, en, line, "unknown diluent %s (declare [diluent] first)", it);
        if (td_strlcpy(items[*n].id, it, TD_ID_LEN) || td_strlcpy(items[*n].ref, ref, TD_REF_LEN))
            return fail(err, en, line, "item too long");
        (*n)++;
    }
    return 0;
}

static int set_val(const td_druglib_t *lib, const td_product_t *p, td_val_t *dst, const char *val, const char *ref,
                   char *err, size_t en, int line, const char *key)
{
    const char *why = check_ref(lib, p, ref);
    if (why) return fail(err, en, line, "%s: %s", key, why);
    if (dst->set) return fail(err, en, line, "%s: duplicate", key);
    if (parse_int(val, &dst->value)) return fail(err, en, line, "%s: not a non-negative integer", key);
    if (td_strlcpy(dst->ref, ref, TD_REF_LEN)) return fail(err, en, line, "%s: reference too long", key);
    dst->set = 1;
    return 0;
}

int td_druglib_parse(const char *text, td_druglib_t *lib, char *err, size_t en)
{
    memset(lib, 0, sizeof(*lib));
    size_t tl = strlen(text);
    char *buf = malloc(tl + 1);
    if (!buf) return fail(err, en, 0, "out of memory");
    memcpy(buf, text, tl + 1);

    sec_t sec = SEC_NONE;
    td_product_t *p = NULL;
    td_diluent_t *d = NULL;
    td_source_t *s = NULL;
    int line = 0, rc = 0;
    char *cur = buf;
    while (cur && rc == 0) {
        char *nl = strchr(cur, '\n');
        if (nl) *nl = 0;
        line++;
        char *l = trim(cur);
        cur = nl ? nl + 1 : NULL;
        char *hash = strchr(l, '#');
        if (hash) { *hash = 0; l = trim(l); }
        if (!*l) continue;

        if (*l == '[') {
            char *close = strchr(l, ']');
            if (!close || close[1]) { rc = fail(err, en, line, "bad section header"); break; }
            *close = 0;
            char *kind = trim(l + 1), *sp = strchr(kind, ' ');
            char *id = sp ? (*sp = 0, trim(sp + 1)) : "";
            if (!strcmp(kind, "library")) { sec = SEC_LIBRARY; continue; }
            if (!*id) { rc = fail(err, en, line, "section needs an id"); break; }
            if (!strcmp(kind, "source")) {
                if (lib->n_sources >= TD_MAX_SRC || td_druglib_source(lib, id)) { rc = fail(err, en, line, "too many/duplicate sources"); break; }
                s = &lib->sources[lib->n_sources++];
                if (td_strlcpy(s->id, id, sizeof(s->id)) || strchr(id, ':') || !strcmp(id, "POLICY") || !strcmp(id, "SYNTHETIC")) {
                    rc = fail(err, en, line, "invalid source id"); break;
                }
                sec = SEC_SOURCE;
            } else if (!strcmp(kind, "diluent")) {
                if (lib->n_diluents >= TD_MAX_DIL || td_druglib_diluent(lib, id)) { rc = fail(err, en, line, "too many/duplicate diluents"); break; }
                d = &lib->diluents[lib->n_diluents++];
                if (td_strlcpy(d->id, id, TD_ID_LEN)) { rc = fail(err, en, line, "diluent id too long"); break; }
                sec = SEC_DILUENT;
            } else if (!strcmp(kind, "product")) {
                if (lib->n_products >= TD_MAX_PROD || td_druglib_product(lib, id)) { rc = fail(err, en, line, "too many/duplicate products"); break; }
                p = &lib->products[lib->n_products++];
                if (td_strlcpy(p->id, id, TD_ID_LEN)) { rc = fail(err, en, line, "product id too long"); break; }
                sec = SEC_PRODUCT;
            } else { rc = fail(err, en, line, "unknown section kind"); break; }
            continue;
        }

        char *eq = strchr(l, '=');
        if (!eq) { rc = fail(err, en, line, "expected key = value"); break; }
        *eq = 0;
        char *key = trim(l), *rawv = trim(eq + 1), *val, *ref;

        switch (sec) {
        case SEC_NONE: rc = fail(err, en, line, "key outside a section"); break;
        case SEC_LIBRARY:
            if (!strcmp(key, "version")) rc = td_strlcpy(lib->version, rawv, sizeof(lib->version)) ? fail(err, en, line, "too long") : 0;
            else rc = fail(err, en, line, "unknown library key");
            break;
        case SEC_SOURCE: {
            char *dst = NULL; size_t n = 0;
            if (!strcmp(key, "title")) { dst = s->title; n = sizeof(s->title); }
            else if (!strcmp(key, "url")) { dst = s->url; n = sizeof(s->url); }
            else if (!strcmp(key, "version")) { dst = s->version; n = sizeof(s->version); }
            else if (!strcmp(key, "accessed")) { dst = s->accessed; n = sizeof(s->accessed); }
            if (!dst) rc = fail(err, en, line, "unknown source key");
            else if (td_strlcpy(dst, rawv, n)) rc = fail(err, en, line, "value too long");
            break;
        }
        case SEC_DILUENT:
            if (!strcmp(key, "name")) rc = td_strlcpy(d->name, rawv, sizeof(d->name)) ? fail(err, en, line, "too long") : 0;
            else rc = fail(err, en, line, "unknown diluent key");
            break;
        case SEC_PRODUCT:
            if (!strcmp(key, "generic")) { rc = td_strlcpy(p->generic, rawv, sizeof(p->generic)) ? fail(err, en, line, "too long") : 0; break; }
            if (!strcmp(key, "review"))  { rc = td_strlcpy(p->review, rawv, sizeof(p->review)) ? fail(err, en, line, "too long") : 0; break; }
            if (!strcmp(key, "kind")) {
                if (!strcmp(rawv, "synthetic")) p->synthetic = 1;
                else if (strcmp(rawv, "drug")) rc = fail(err, en, line, "kind must be drug or synthetic");
                break;
            }
            split_ref(rawv, &val, &ref);
            if (!strcmp(key, "strength_mg")) { rc = set_val(lib, p, &p->strength_mg, val, ref, err, en, line, key); break; }
            if (!strcmp(key, "max_daily_dose_mg")) { rc = set_val(lib, p, &p->max_daily_dose_mg, val, ref, err, en, line, key); break; }
            if (!strcmp(key, "routes") || !strcmp(key, "population")) {
                /* items may carry their own reference: "adult@S1:a, pediatric@S1:b"; else the line's */
                int is_route = key[0] == 'r';
                uint32_t mask = 0;
                char *save = NULL;
                for (char *it = strtok_r(val, ",", &save); it; it = strtok_r(NULL, ",", &save)) {
                    char *at = strchr(it, '@');
                    const char *iref = ref;
                    if (at) { *at = 0; iref = trim(at + 1); }
                    it = trim(it);
                    const char *why = check_ref(lib, p, iref);
                    if (why) { rc = fail(err, en, line, "%s %s: %s", key, it, why); break; }
                    uint32_t b = is_route ? td_route_from_str(it) : td_population_from_str(it);
                    if (!b) { rc = fail(err, en, line, "unknown %s value", key); break; }
                    mask |= 1u << b;
                    if (is_route) td_strlcpy(p->routes_ref, iref, TD_REF_LEN);
                    else td_strlcpy(p->pop_ref[b], iref, TD_REF_LEN);
                }
                if (rc) break;
                if (is_route) p->routes_mask = mask; else p->pop_mask = mask;
                break;
            }
            {
                static const struct { const char *k; size_t off; } V[] = {
                    { "pediatric.max_dose_mg_per_kg", offsetof(td_product_t, ped_max_dose_mg_per_kg) },
                    { "pediatric.max_daily_dose_mg", offsetof(td_product_t, ped_max_daily_dose_mg) },
                    { "neonate.max_age_days", offsetof(td_product_t, neo_max_age_days) },
                    { "neonate.premature_contraindicated_below_pma_weeks", offsetof(td_product_t, neo_premature_pma_weeks) },
                    { "neonate.hyperbilirubinemia_contraindicated", offsetof(td_product_t, neo_hyperbili_contraindicated) },
                    { "neonate.calcium_iv_contraindicated", offsetof(td_product_t, neo_calcium_iv_contraindicated) },
                };
                int hit = 0;
                for (size_t i = 0; i < sizeof(V) / sizeof(V[0]); i++)
                    if (!strcmp(key, V[i].k)) { hit = 1; rc = set_val(lib, p, (td_val_t *)((char *)p + V[i].off), val, ref, err, en, line, key); break; }
                if (hit) break;
            }
            /* route-scoped keys: iv.diluents, im.forbidden, iv.max_conc_mg_per_ml, ... */
            uint32_t r = TD_ROUTE_UNKNOWN;
            const char *sub = NULL;
            if (!strncmp(key, "iv.", 3)) { r = TD_ROUTE_IV; sub = key + 3; }
            else if (!strncmp(key, "im.", 3)) { r = TD_ROUTE_IM; sub = key + 3; }
            if (!sub) { rc = fail(err, en, line, "unknown product key %s", key); break; }
            td_route_rules_t *rr = &p->route[r];
            if (!strcmp(sub, "diluents")) rc = parse_list(lib, p, val, ref, rr->allowed, &rr->n_allowed, err, en, line);
            else if (!strcmp(sub, "forbidden")) rc = parse_list(lib, p, val, ref, rr->forbidden, &rr->n_forbidden, err, en, line);
            else if (!strcmp(sub, "max_conc_mg_per_ml")) rc = set_val(lib, p, &rr->max_conc_mg_per_ml, val, ref, err, en, line, key);
            else if (!strcmp(sub, "recon_volume_ul")) rc = set_val(lib, p, &rr->recon_volume_ul, val, ref, err, en, line, key);
            else rc = fail(err, en, line, "unknown product key %s", key);
            break;
        }
    }
    free(buf);
    if (rc) return rc;

    /* whole-library checks */
    for (int i = 0; i < lib->n_sources; i++)
        if (!lib->sources[i].title[0] || !lib->sources[i].url[0] || !lib->sources[i].version[0] || !lib->sources[i].accessed[0])
            return fail(err, en, 0, "source %s missing title/url/version/accessed", lib->sources[i].id);
    for (int i = 0; i < lib->n_products; i++) {
        const td_product_t *q = &lib->products[i];
        if (!q->routes_mask || !q->pop_mask || !q->max_daily_dose_mg.set || !q->strength_mg.set || !q->review[0])
            return fail(err, en, 0, "product %s missing routes/population/max_daily_dose_mg/strength_mg/review", q->id);
        if ((q->pop_mask & ((1u << TD_POP_PEDIATRIC) | (1u << TD_POP_NEONATE))) &&
            (!q->ped_max_dose_mg_per_kg.set || !q->ped_max_daily_dose_mg.set))
            return fail(err, en, 0, "product %s covers pediatric/neonate but lacks pediatric.max_dose_mg_per_kg/max_daily_dose_mg", q->id);
        if ((q->pop_mask & (1u << TD_POP_NEONATE)) &&
            (!q->neo_max_age_days.set || !q->neo_premature_pma_weeks.set || !q->neo_hyperbili_contraindicated.set ||
             !q->neo_calcium_iv_contraindicated.set))
            return fail(err, en, 0, "product %s covers neonates but lacks a neonate.* rule", q->id);
        for (uint32_t r = TD_ROUTE_IV; r <= TD_ROUTE_IM; r++)
            if ((q->routes_mask & (1u << r)) && q->route[r].n_allowed == 0)
                return fail(err, en, 0, "product %s route %s has no allowed diluents", q->id, td_route_str(r));
    }
    if (!lib->version[0]) return fail(err, en, 0, "missing [library] version");
    err[0] = 0;
    return 0;
}

const td_product_t *td_druglib_product(const td_druglib_t *lib, const char *id)
{
    for (int i = 0; i < lib->n_products; i++) if (!strcmp(lib->products[i].id, id)) return &lib->products[i];
    return NULL;
}
const td_diluent_t *td_druglib_diluent(const td_druglib_t *lib, const char *id)
{
    for (int i = 0; i < lib->n_diluents; i++) if (!strcmp(lib->diluents[i].id, id)) return &lib->diluents[i];
    return NULL;
}
const td_source_t *td_druglib_source(const td_druglib_t *lib, const char *id)
{
    for (int i = 0; i < lib->n_sources; i++) if (!strcmp(lib->sources[i].id, id)) return &lib->sources[i];
    return NULL;
}
