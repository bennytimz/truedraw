/*
 * TrueDraw deterministic rule engine (portable C, host-tested). No AI, no heuristics:
 * every rule is a fixed check against the drug library, and every failure names its rule
 * and the library reference (source anchor) it rests on. All rules are evaluated so a
 * rejection explains everything that is wrong, not just the first thing.
 */
#ifndef TD_RULES_H
#define TD_RULES_H

#include <stdint.h>
#include "td_druglib.h"
#include "td_order.h"

#define TD_MAX_FINDINGS 8

typedef enum { TD_VERDICT_NONE = 0, TD_VERDICT_PASS = 1, TD_VERDICT_FAIL = 2 } td_verdict_t;

typedef struct {
    char rule_id[12];          /* e.g. RULE-006 */
    char ref[TD_REF_LEN];      /* library reference, e.g. S1:WARNINGS-Lidocaine */
    char msg[96];
} td_finding_t;

typedef struct {
    uint32_t     verdict;      /* td_verdict_t */
    uint32_t     n_findings;   /* failures only; PASS has 0 */
    uint64_t     order_hash;   /* td_order_hash() of the evaluated order */
    td_finding_t findings[TD_MAX_FINDINGS];
} td_rule_result_t;

void td_rules_eval(const td_druglib_t *lib, const td_order_t *o, td_rule_result_t *res);

/* Rule IDs (stable; referenced by tests, docs and the traceability matrix). */
#define TD_RULE_APPROVAL      "RULE-001"  /* pharmacist approval present */
#define TD_RULE_PRODUCT       "RULE-002"  /* product in library */
#define TD_RULE_POPULATION    "RULE-003"  /* population in library scope */
#define TD_RULE_ROUTE         "RULE-004"  /* route allowed for product */
#define TD_RULE_DILUENT_KNOWN "RULE-005"  /* diluent in library */
#define TD_RULE_DIL_FORBIDDEN "RULE-006"  /* diluent explicitly forbidden for route */
#define TD_RULE_DIL_ALLOWED   "RULE-007"  /* diluent listed as compatible for route */
#define TD_RULE_DOSE          "RULE-008"  /* 0 < dose <= max total daily dose */
#define TD_RULE_VOLUME        "RULE-009"  /* final volume > 0 */
#define TD_RULE_CONC          "RULE-010"  /* concentration <= route maximum (IV: infusion range per label) */
#define TD_RULE_PATIENT_DATA  "RULE-011"  /* patient facts required for the population are stated */
#define TD_RULE_DOSE_PER_KG   "RULE-012"  /* paediatric/neonate: dose <= mg/kg limit x weight */
#define TD_RULE_NEONATE_AGE   "RULE-013"  /* population consistent with the label's neonate definition (<= 28 days) */
#define TD_RULE_PREMATURE     "RULE-014"  /* premature: contraindicated below the label's postmenstrual age */
#define TD_RULE_HYPERBILI     "RULE-015"  /* hyperbilirubinemic neonate: contraindicated */
#define TD_RULE_NEO_CALCIUM   "RULE-016"  /* neonate requiring calcium-containing IV solutions: contraindicated */

#endif
