#define _POSIX_C_SOURCE 200809L
#include "td_order.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

int td_strlcpy(char *dst, const char *src, size_t n)
{
    size_t l = strlen(src);
    if (n == 0) return -1;
    if (l >= n) { memcpy(dst, src, n - 1); dst[n - 1] = 0; return -1; }
    memcpy(dst, src, l + 1);
    return 0;
}

const char *td_route_str(uint32_t r)
{
    switch (r) { case TD_ROUTE_IV: return "IV"; case TD_ROUTE_IM: return "IM"; default: return "UNKNOWN"; }
}
uint32_t td_route_from_str(const char *s)
{
    if (!strcmp(s, "IV")) return TD_ROUTE_IV;
    if (!strcmp(s, "IM")) return TD_ROUTE_IM;
    return TD_ROUTE_UNKNOWN;
}
const char *td_population_str(uint32_t p)
{
    switch (p) {
    case TD_POP_ADULT: return "adult"; case TD_POP_PEDIATRIC: return "pediatric";
    case TD_POP_NEONATE: return "neonate"; default: return "unknown";
    }
}
uint32_t td_population_from_str(const char *s)
{
    if (!strcmp(s, "adult")) return TD_POP_ADULT;
    if (!strcmp(s, "pediatric")) return TD_POP_PEDIATRIC;
    if (!strcmp(s, "neonate")) return TD_POP_NEONATE;
    return TD_POP_UNKNOWN;
}

const char *td_tri_str(uint32_t t)
{
    switch (t) { case TD_TRI_NO: return "no"; case TD_TRI_YES: return "yes"; default: return "unknown"; }
}
static uint32_t tri_from_str(const char *s)
{
    if (!strcmp(s, "yes")) return TD_TRI_YES;
    if (!strcmp(s, "no")) return TD_TRI_NO;
    return TD_TRI_UNKNOWN;
}

static int parse_i32(const char *s, int32_t *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != 0 || v < INT32_MIN || v > INT32_MAX) return -1;
    *out = (int32_t)v;
    return 0;
}

/* trim in place */
static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

enum { K_ORDER_ID, K_PATIENT, K_POP, K_ROUTE, K_PRODUCT, K_DILUENT, K_DOSE, K_VOL, K_APPROVED,
       K_WEIGHT, K_AGE, K_PREM, K_GA, K_BILI, K_CA, K_N };
static const char *const keys[K_N] = {
    "order_id", "patient_ref", "population", "route", "product_id", "diluent_id",
    "dose_mg", "final_volume_ul", "approved_by",
    "weight_g", "age_days", "premature", "gestational_age_weeks", "hyperbilirubinemic", "requires_calcium_iv"
};
/* Keys every order must have; the rest are optional here and required by the rules where relevant. */
#define REQUIRED_KEYS ((1u << K_ORDER_ID) | (1u << K_PATIENT) | (1u << K_POP) | (1u << K_ROUTE) | (1u << K_PRODUCT) | \
                       (1u << K_DILUENT) | (1u << K_DOSE) | (1u << K_VOL))

int td_order_parse(const char *text, td_order_t *o, const char **err)
{
    char buf[4096];
    unsigned seen = 0;
    const char *e = NULL;
    memset(o, 0, sizeof(*o));
    o->age_days = TD_AGE_UNKNOWN;
    if (td_strlcpy(buf, text, sizeof(buf)) != 0) { *err = "order text too long"; return -1; }

    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *l = trim(line);
        if (*l == 0 || *l == '#') continue;
        char *eq = strchr(l, '=');
        if (!eq) { *err = "line without '='"; return -1; }
        *eq = 0;
        char *k = trim(l), *v = trim(eq + 1);
        int ki = -1;
        for (int i = 0; i < K_N; i++) if (!strcmp(k, keys[i])) { ki = i; break; }
        if (ki < 0) { *err = "unknown key"; return -1; }
        if (seen & (1u << ki)) { *err = "duplicate key"; return -1; }
        seen |= 1u << ki;
        int rc = 0;
        switch (ki) {
        case K_ORDER_ID: rc = td_strlcpy(o->order_id, v, TD_ID_LEN); break;
        case K_PATIENT:  rc = td_strlcpy(o->patient_ref, v, TD_ID_LEN); break;
        case K_PRODUCT:  rc = td_strlcpy(o->product_id, v, TD_ID_LEN); break;
        case K_DILUENT:  rc = td_strlcpy(o->diluent_id, v, TD_ID_LEN); break;
        case K_APPROVED: rc = td_strlcpy(o->approved_by, v, TD_ID_LEN); break;
        case K_POP:   o->population = td_population_from_str(v); if (!o->population) e = "unknown population"; break;
        case K_ROUTE: o->route = td_route_from_str(v); if (!o->route) e = "unknown route"; break;
        case K_DOSE:  if (parse_i32(v, &o->dose_mg)) e = "dose_mg is not an integer"; break;
        case K_VOL:   if (parse_i32(v, &o->final_volume_ul)) e = "final_volume_ul is not an integer"; break;
        case K_WEIGHT: if (parse_i32(v, &o->weight_g) || o->weight_g <= 0) e = "weight_g must be a positive integer"; break;
        case K_AGE:    if (parse_i32(v, &o->age_days) || o->age_days < 0) e = "age_days must be a non-negative integer"; break;
        case K_GA:     if (parse_i32(v, &o->gestational_age_weeks) || o->gestational_age_weeks <= 0) e = "gestational_age_weeks must be a positive integer"; break;
        case K_PREM: case K_BILI: case K_CA: {
            uint32_t t = tri_from_str(v);
            if (!t) { e = "expected yes or no"; break; }
            if (ki == K_PREM) o->premature = t; else if (ki == K_BILI) o->hyperbilirubinemic = t; else o->requires_calcium_iv = t;
            break;
        }
        }
        if (rc) { *err = "value too long"; return -1; }
        if (e) { *err = e; return -1; }
    }
    /* approved_by is optional at parse time: an unapproved order is a valid draft that the
     * rule engine must reject (RULE-001), so the pharmacist gate is tested, not assumed. */
    unsigned required = REQUIRED_KEYS;
    if ((seen & required) != required) { *err = "missing required key"; return -1; }
    *err = NULL;
    return 0;
}

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ull; }
    return h;
}

uint64_t td_order_hash(const td_order_t *o)
{
    uint64_t h = 0xcbf29ce484222325ull;
    const char sep = '|';
#define HS(s) do { h = fnv(h, (s), strnlen((s), TD_ID_LEN)); h = fnv(h, &sep, 1); } while (0)
#define HI(x) do { uint32_t _v = (uint32_t)(x); unsigned char _b[4] = { (unsigned char)_v, (unsigned char)(_v >> 8), \
                   (unsigned char)(_v >> 16), (unsigned char)(_v >> 24) }; h = fnv(h, _b, 4); h = fnv(h, &sep, 1); } while (0)
    HS(o->order_id); HS(o->patient_ref); HI(o->population); HI(o->route);
    HS(o->product_id); HS(o->diluent_id); HI(o->dose_mg); HI(o->final_volume_ul); HS(o->approved_by);
    HI(o->weight_g); HI(o->age_days); HI(o->premature); HI(o->gestational_age_weeks); HI(o->hyperbilirubinemic);
    HI(o->requires_calcium_iv);
#undef HS
#undef HI
    return h;
}
