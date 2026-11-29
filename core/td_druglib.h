/*
 * TrueDraw drug library (portable C, host-tested).
 *
 * Text format, one "key = value @REF" per line inside sections:
 *   [source S1]            title/url/version/accessed — a citable document
 *   [diluent SWFI]         name
 *   [product CEFTRIAXONE-1G]
 *
 * Provenance is enforced by the loader, not by convention:
 *   - every clinical value in a product needs a trailing "@REF" (or per list item "ID@REF");
 *   - REF is "<SRC>:<anchor>" where SRC is a declared [source], or "POLICY:<anchor>" for a
 *     TrueDraw engineering/scope decision (never a clinical fact), or "SYNTHETIC" which is
 *     only allowed in products with "kind = synthetic";
 *   - a drug product may not cite SYNTHETIC, and a synthetic product may not cite sources.
 */
#ifndef TD_DRUGLIB_H
#define TD_DRUGLIB_H

#include <stddef.h>
#include <stdint.h>
#include "td_order.h"

#define TD_REF_LEN   48
#define TD_MAX_LIST  12
#define TD_MAX_PROD  8
#define TD_MAX_DIL   24
#define TD_MAX_SRC   8

typedef struct { char id[TD_ID_LEN]; char ref[TD_REF_LEN]; } td_item_t;
typedef struct { int set; int32_t value; char ref[TD_REF_LEN]; } td_val_t;

typedef struct {
    int       n_allowed, n_forbidden;
    td_item_t allowed[TD_MAX_LIST];
    td_item_t forbidden[TD_MAX_LIST];
    td_val_t  max_conc_mg_per_ml;
    td_val_t  recon_volume_ul;
} td_route_rules_t;

typedef struct {
    char     id[TD_ID_LEN];
    char     generic[48];
    int      synthetic;
    char     review[48];               /* reviewer status, e.g. UNREVIEWED */
    td_val_t strength_mg;
    td_val_t max_daily_dose_mg;
    uint32_t routes_mask;  char routes_ref[TD_REF_LEN];       /* bit (1<<td_route_t) */
    uint32_t pop_mask;     char pop_ref[4][TD_REF_LEN];       /* bit (1<<td_population_t); per-population source */
    /* Paediatric (applied to pediatric AND neonate orders): S1 gives doses per indication; TrueDraw has no
     * indication field and enforces the label's upper envelope (meningitis: 100 mg/kg, not to exceed 4 g). */
    td_val_t ped_max_dose_mg_per_kg;
    td_val_t ped_max_daily_dose_mg;
    /* Neonate (S1 CONTRAINDICATIONS) */
    td_val_t neo_max_age_days;              /* "neonates (<= 28 days)" */
    td_val_t neo_premature_pma_weeks;       /* premature: contraindicated below this postmenstrual age */
    td_val_t neo_hyperbili_contraindicated; /* 1 = yes */
    td_val_t neo_calcium_iv_contraindicated;/* 1 = yes */
    td_route_rules_t route[3];         /* indexed by td_route_t */
} td_product_t;

typedef struct { char id[TD_ID_LEN]; char name[64]; } td_diluent_t;
typedef struct { char id[8]; char title[128]; char url[160]; char version[64]; char accessed[16]; } td_source_t;

typedef struct {
    char         version[32];
    int          n_products, n_diluents, n_sources;
    td_product_t products[TD_MAX_PROD];
    td_diluent_t diluents[TD_MAX_DIL];
    td_source_t  sources[TD_MAX_SRC];
} td_druglib_t;

/* Returns 0, or -1 with a "line N: reason" message in err. */
int td_druglib_parse(const char *text, td_druglib_t *lib, char *err, size_t errlen);

const td_product_t *td_druglib_product(const td_druglib_t *lib, const char *id);
const td_diluent_t *td_druglib_diluent(const td_druglib_t *lib, const char *id);
const td_source_t  *td_druglib_source(const td_druglib_t *lib, const char *id);

#endif
