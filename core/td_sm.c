#include "td_sm.h"

#define B(s) (1u << (s))
/* Safety states an active state may always enter. */
#define SAFETY (B(TD_ST_INHIBITED) | B(TD_ST_SAFE_STOP) | B(TD_ST_ESTOP) | B(TD_ST_QUARANTINE) | B(TD_ST_FAULT))

/* THE transition table: allowed[from] = bitmask of legal 'to' states. */
static const uint32_t allowed[TD_ST_COUNT] = {
    [TD_ST_BOOT]              = B(TD_ST_SELF_TEST) | SAFETY,
    [TD_ST_SELF_TEST]         = B(TD_ST_HOMING) | SAFETY,
    [TD_ST_HOMING]            = B(TD_ST_IDLE) | SAFETY,
    [TD_ST_IDLE]              = B(TD_ST_ORDER_PENDING) | SAFETY,
    [TD_ST_ORDER_PENDING]     = B(TD_ST_PHARMACIST_REVIEW) | B(TD_ST_IDLE) | SAFETY,
    [TD_ST_PHARMACIST_REVIEW] = B(TD_ST_RULE_CHECK) | B(TD_ST_IDLE) | SAFETY,
    [TD_ST_RULE_CHECK]        = B(TD_ST_VERIFY_KIT) | B(TD_ST_IDLE) | SAFETY,          /* IDLE = order rejected */
    [TD_ST_VERIFY_KIT]        = B(TD_ST_RECONSTITUTE) | SAFETY,                        /* kit fail -> INHIBITED */
    [TD_ST_RECONSTITUTE]      = B(TD_ST_DRAW) | SAFETY,
    [TD_ST_DRAW]              = B(TD_ST_WEIGH) | SAFETY,
    [TD_ST_WEIGH]             = B(TD_ST_INDEPENDENT_CHECK) | SAFETY,
    [TD_ST_INDEPENDENT_CHECK] = B(TD_ST_RELEASE_READY) | SAFETY,                       /* mismatch -> QUARANTINE */
    [TD_ST_RELEASE_READY]     = B(TD_ST_RELEASED) | SAFETY,
    [TD_ST_RELEASED]          = B(TD_ST_IDLE) | SAFETY,
    /* exits from safety states: always deliberate, never back into the middle of a preparation */
    [TD_ST_INHIBITED]         = B(TD_ST_IDLE) | B(TD_ST_ESTOP) | B(TD_ST_FAULT) | B(TD_ST_RECOVERY_RECONCILIATION),
    [TD_ST_SAFE_STOP]         = B(TD_ST_RECOVERY_RECONCILIATION) | B(TD_ST_ESTOP) | B(TD_ST_FAULT),
    [TD_ST_ESTOP]             = B(TD_ST_RECOVERY_RECONCILIATION),
    [TD_ST_FAULT]             = B(TD_ST_RECOVERY_RECONCILIATION) | B(TD_ST_ESTOP),
    [TD_ST_RECOVERY_RECONCILIATION] = B(TD_ST_QUARANTINE) | B(TD_ST_IDLE) | B(TD_ST_ESTOP) | B(TD_ST_FAULT),
    [TD_ST_QUARANTINE]        = B(TD_ST_IDLE) | B(TD_ST_ESTOP) | B(TD_ST_FAULT),
};

static const char *const names[TD_ST_COUNT] = {
    "BOOT", "SELF_TEST", "HOMING", "IDLE", "ORDER_PENDING", "PHARMACIST_REVIEW", "RULE_CHECK",
    "VERIFY_KIT", "RECONSTITUTE", "DRAW", "WEIGH", "INDEPENDENT_CHECK", "RELEASE_READY", "RELEASED",
    "INHIBITED", "SAFE_STOP", "ESTOP", "QUARANTINE", "FAULT", "RECOVERY_RECONCILIATION",
};

void td_sm_init(td_sm_t *sm) { sm->state = TD_ST_BOOT; sm->n_transitions = 0; sm->n_rejected = 0; }

int td_sm_allowed(uint32_t from, uint32_t to)
{
    if (from >= TD_ST_COUNT || to >= TD_ST_COUNT) return 0;
    return (allowed[from] & B(to)) != 0;
}

int td_sm_go(td_sm_t *sm, uint32_t to)
{
    if (!td_sm_allowed(sm->state, to)) { sm->n_rejected++; return -1; }
    sm->state = to;
    sm->n_transitions++;
    return 0;
}

int td_sm_is_safety(uint32_t s) { return s >= TD_ST_INHIBITED && s < TD_ST_COUNT; }

const char *td_state_str(uint32_t s) { return s < TD_ST_COUNT ? names[s] : "INVALID"; }
