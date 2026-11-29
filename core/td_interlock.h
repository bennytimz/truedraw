/*
 * TrueDraw safety interlock decision logic (portable C, host-tested).
 *
 * States: INHIBITED (boot default) -> ARMED -> TRIPPED. Leaving TRIPPED needs a logged reset
 * with an operator id and returns to INHIBITED, never directly to ARMED.
 *
 * Arming requires ALL of: a rule-engine PASS for exactly the requested order hash (reported to
 * the interlock by the rule engine, not by the controller), the interlock's OWN kit identity
 * check, sash closed, fresh VALID scale data and a fresh controller heartbeat. On arming it
 * issues a short-lived permit {order_hash, permit_seq, expiry}. The arm driver asks the
 * interlock to validate the permit for every motion command; any doubt => reject.
 */
#ifndef TD_INTERLOCK_H
#define TD_INTERLOCK_H

#include <stdint.h>
#include "td_order.h"

typedef enum { TD_ILK_INHIBITED = 0, TD_ILK_ARMED = 1, TD_ILK_TRIPPED = 2 } td_ilk_state_t;

/* Reason bits: why arming is blocked, why a hold failed, or why a permit is invalid. */
#define TD_ILK_R_NO_RULE_PASS  0x0001u  /* no rule PASS for this exact order hash */
#define TD_ILK_R_KIT           0x0002u  /* kit identity check failed / not done */
#define TD_ILK_R_SASH_OPEN     0x0004u
#define TD_ILK_R_SCALE_STALE   0x0008u  /* scale not VALID or older than limit */
#define TD_ILK_R_HB_STALE      0x0010u  /* controller heartbeat older than limit */
#define TD_ILK_R_TRIPPED       0x0020u  /* interlock is TRIPPED */
#define TD_ILK_R_NOT_ARMED     0x0040u
#define TD_ILK_R_WRONG_ORDER   0x0080u  /* permit/request for a different order */
#define TD_ILK_R_WRONG_SEQ     0x0100u  /* permit from an earlier arming */
#define TD_ILK_R_EXPIRED       0x0200u
#define TD_ILK_R_NO_REQUEST    0x0400u
#define TD_ILK_R_MASS          0x0800u  /* independent mass cross-check failed */
#define TD_ILK_R_FORCE         0x1000u  /* plunger force over the interlock's own limit while the plunger moves */
#define TD_ILK_R_CTRL_STOP     0x2000u  /* controller reports a safety state (SAFE_STOP/QUARANTINE/...): revoke */
#define TD_ILK_R_RESTARTED     0x4000u  /* this interlock instance replaced one that died: starts TRIPPED, needs a logged operator reset */

typedef struct {
    uint64_t rule_pass_hash;   /* hash the rule engine reported PASS for (0 = none) */
    uint64_t request_hash;     /* order the controller asks to run */
    int      kit_ok;           /* interlock's own kit identity result for request_hash */
    int      sash_closed;
    uint32_t scale_valid;      /* scale sample flagged VALID */
    uint64_t scale_age_ns;
    uint64_t hb_age_ns;        /* time since last controller heartbeat */
    int      plunger_active;   /* read by the interlock directly from the plant (same sensor as the driver: common cause) */
    int32_t  force_mn;
    int      ctrl_safety_state;/* last heartbeat reported a safety/failure state */
} td_ilk_inputs_t;

typedef struct {
    uint64_t max_scale_age_ns;
    uint64_t max_hb_age_ns;
    uint64_t permit_ttl_ns;
    int32_t  max_force_mn;     /* 0 = no force check */
} td_ilk_limits_t;

typedef struct {
    uint32_t state;
    uint64_t order_hash;       /* order the current/last permit is for */
    uint32_t permit_seq;       /* increments on every arming */
    uint64_t permit_expiry_ns;
    uint32_t trip_reason;
    uint64_t n_arms, n_trips, n_permit_ok, n_permit_denied;
} td_ilk_t;

void     td_ilk_init(td_ilk_t *k);
/* Conditions that would block arming (0 = none). Pure function. */
uint32_t td_ilk_blockers(const td_ilk_inputs_t *in, const td_ilk_limits_t *lim);
/* INHIBITED -> ARMED if no blockers; returns blockers (0 = armed). */
uint32_t td_ilk_try_arm(td_ilk_t *k, const td_ilk_inputs_t *in, const td_ilk_limits_t *lim, uint64_t now);
/* While ARMED: re-check conditions; extend permit if OK, else TRIP. Returns violations. */
uint32_t td_ilk_supervise(td_ilk_t *k, const td_ilk_inputs_t *in, const td_ilk_limits_t *lim, uint64_t now);
void     td_ilk_trip(td_ilk_t *k, uint32_t reason);
int      td_ilk_reset(td_ilk_t *k, const char *operator_id);   /* TRIPPED -> INHIBITED; 0 ok */
void     td_ilk_disarm(td_ilk_t *k);                           /* ARMED -> INHIBITED (normal end) */
/* Validate a permit presented by the arm driver. 0 = valid, else reason bits. Counts result. */
uint32_t td_ilk_permit_check(td_ilk_t *k, uint64_t order_hash, uint32_t permit_seq, uint64_t now);

/* Kit identity: barcodes are "ID|LOT=...|EXP=YYYY-MM". Checks product and diluent IDs match
 * the order and neither is expired relative to today_yyyy_mm. 0 = OK, else a short reason. */
const char *td_kit_check(const td_order_t *o, const char *drug_barcode, const char *diluent_barcode,
                         const char *today_yyyy_mm);

const char *td_ilk_state_str(uint32_t s);
/* Render reason bits as "A|B|C" into buf. */
const char *td_ilk_reason_str(uint32_t r, char *buf, unsigned n);

#endif
