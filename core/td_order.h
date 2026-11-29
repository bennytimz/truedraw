/*
 * TrueDraw order model (portable C, host-tested).
 *
 * An order is what the pharmacist approves and the rule engine checks. All quantities are
 * integers with explicit units in the field name (mg, uL). The canonical order hash binds a
 * rule-engine PASS to this exact order: the interlock arms only for the hash that passed.
 * The hash is FNV-1a 64 - an integrity/identity binding, NOT a cryptographic signature;
 * authenticity comes from which QNX process delivers it (see docs/architecture).
 */
#ifndef TD_ORDER_H
#define TD_ORDER_H

#include <stdint.h>
#include <stddef.h>

#define TD_ID_LEN 32

typedef enum { TD_ROUTE_UNKNOWN = 0, TD_ROUTE_IV = 1, TD_ROUTE_IM = 2 } td_route_t;
typedef enum { TD_POP_UNKNOWN = 0, TD_POP_ADULT = 1, TD_POP_PEDIATRIC = 2, TD_POP_NEONATE = 3 } td_population_t;
/* Yes/no patient facts the pharmacist states on the order. UNKNOWN is never treated as "no". */
typedef enum { TD_TRI_UNKNOWN = 0, TD_TRI_NO = 1, TD_TRI_YES = 2 } td_tri_t;
#define TD_AGE_UNKNOWN (-1)

typedef struct {
    char     order_id[TD_ID_LEN];
    char     patient_ref[TD_ID_LEN];   /* synthetic reference only, never real patient data */
    uint32_t population;               /* td_population_t */
    uint32_t route;                    /* td_route_t */
    char     product_id[TD_ID_LEN];    /* drug-library product, e.g. CEFTRIAXONE-1G */
    char     diluent_id[TD_ID_LEN];    /* drug-library diluent, e.g. SWFI */
    int32_t  dose_mg;
    int32_t  final_volume_ul;          /* final volume of the preparation */
    char     approved_by[TD_ID_LEN];   /* demo pharmacist identity, e.g. PHARM-DEMO-01 */
    /* Patient facts (synthetic). Optional at parse time; the rule engine requires them by population
     * (RULE-011). population is declared by the pharmacist: S1 defines neonates as <= 28 days but gives
     * no adult/paediatric age boundary, so TrueDraw does not infer adult vs paediatric from age. */
    int32_t  weight_g;                 /* 0 = not stated */
    int32_t  age_days;                 /* chronological age; TD_AGE_UNKNOWN = not stated */
    uint32_t premature;                /* td_tri_t */
    int32_t  gestational_age_weeks;    /* at birth; 0 = not stated (needed when premature = yes) */
    uint32_t hyperbilirubinemic;       /* td_tri_t */
    uint32_t requires_calcium_iv;      /* td_tri_t: requires (or is expected to require) calcium-containing IV solutions */
} td_order_t;

/* Parse "key = value" lines (manual/deterministic order path). Unknown keys, duplicate keys,
 * malformed numbers or missing required keys are errors. Returns 0 or -1 with *err set. */
int td_order_parse(const char *text, td_order_t *o, const char **err);

uint64_t td_order_hash(const td_order_t *o);

const char *td_route_str(uint32_t r);
uint32_t td_route_from_str(const char *s);
const char *td_population_str(uint32_t p);
const char *td_tri_str(uint32_t t);
uint32_t td_population_from_str(const char *s);

/* Safe bounded copy that always NUL-terminates; returns 0, or -1 if truncated. */
int td_strlcpy(char *dst, const char *src, size_t n);

#endif
