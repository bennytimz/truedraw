/*
 * TrueDraw controller state machine (portable C, host-tested).
 * All legal transitions live in ONE table (td_sm.c: allowed[]). Anything not in it is
 * rejected and counted; the caller logs it. Safety states are reachable from every active state.
 */
#ifndef TD_SM_H
#define TD_SM_H

#include <stdint.h>

typedef enum {
    TD_ST_BOOT, TD_ST_SELF_TEST, TD_ST_HOMING, TD_ST_IDLE, TD_ST_ORDER_PENDING,
    TD_ST_PHARMACIST_REVIEW, TD_ST_RULE_CHECK, TD_ST_VERIFY_KIT, TD_ST_RECONSTITUTE,
    TD_ST_DRAW, TD_ST_WEIGH, TD_ST_INDEPENDENT_CHECK, TD_ST_RELEASE_READY, TD_ST_RELEASED,
    /* safety / failure states */
    TD_ST_INHIBITED, TD_ST_SAFE_STOP, TD_ST_ESTOP, TD_ST_QUARANTINE, TD_ST_FAULT,
    TD_ST_RECOVERY_RECONCILIATION,
    TD_ST_COUNT
} td_state_t;

typedef struct {
    uint32_t state;
    uint64_t n_transitions;
    uint64_t n_rejected;
} td_sm_t;

void        td_sm_init(td_sm_t *sm);                 /* state = BOOT */
int         td_sm_allowed(uint32_t from, uint32_t to);
int         td_sm_go(td_sm_t *sm, uint32_t to);      /* 0 = done, -1 = rejected (state unchanged) */
int         td_sm_is_safety(uint32_t s);
const char *td_state_str(uint32_t s);

#endif
