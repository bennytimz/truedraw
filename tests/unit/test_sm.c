/* Host unit tests: controller transition table. */
#include "td_sm.h"
#include "tdtest.h"

int main(void)
{
    td_sm_t sm;
    td_sm_init(&sm);
    CHECK(sm.state == TD_ST_BOOT);

    /* the happy path, in order */
    const uint32_t path[] = { TD_ST_SELF_TEST, TD_ST_HOMING, TD_ST_IDLE, TD_ST_ORDER_PENDING, TD_ST_PHARMACIST_REVIEW,
        TD_ST_RULE_CHECK, TD_ST_VERIFY_KIT, TD_ST_RECONSTITUTE, TD_ST_DRAW, TD_ST_WEIGH, TD_ST_INDEPENDENT_CHECK,
        TD_ST_RELEASE_READY, TD_ST_RELEASED, TD_ST_IDLE };
    for (unsigned i = 0; i < sizeof(path) / sizeof(path[0]); i++) CHECK(td_sm_go(&sm, path[i]) == 0);
    CHECK(sm.n_rejected == 0);

    /* every safety state is reachable from every active (non-safety) state; ESTOP and FAULT from everywhere but ESTOP->FAULT */
    for (uint32_t s = 0; s < TD_ST_INHIBITED; s++) {
        CHECK(td_sm_allowed(s, TD_ST_INHIBITED) && td_sm_allowed(s, TD_ST_SAFE_STOP) && td_sm_allowed(s, TD_ST_ESTOP)
              && td_sm_allowed(s, TD_ST_QUARANTINE) && td_sm_allowed(s, TD_ST_FAULT));
    }
    for (uint32_t s = TD_ST_INHIBITED; s < TD_ST_COUNT; s++) if (s != TD_ST_ESTOP) CHECK(td_sm_allowed(s, TD_ST_ESTOP));

    /* no safety state may jump back into a preparation step (never auto-resume) */
    for (uint32_t s = TD_ST_INHIBITED; s < TD_ST_COUNT; s++)
        for (uint32_t t = TD_ST_ORDER_PENDING; t <= TD_ST_RELEASED; t++) CHECK(!td_sm_allowed(s, t));

    /* skipping gates is illegal */
    CHECK(!td_sm_allowed(TD_ST_RULE_CHECK, TD_ST_RECONSTITUTE));
    CHECK(!td_sm_allowed(TD_ST_IDLE, TD_ST_DRAW));
    CHECK(!td_sm_allowed(TD_ST_VERIFY_KIT, TD_ST_IDLE));       /* kit failure must go via INHIBITED */
    CHECK(!td_sm_allowed(TD_ST_WEIGH, TD_ST_RELEASED));
    CHECK(!td_sm_allowed(TD_ST_ESTOP, TD_ST_IDLE));             /* ESTOP exits only via reconciliation */
    CHECK(!td_sm_allowed(99, TD_ST_IDLE) && !td_sm_allowed(TD_ST_IDLE, 99));

    /* rejected transition leaves state unchanged and is counted */
    td_sm_init(&sm);
    CHECK(td_sm_go(&sm, TD_ST_DRAW) == -1 && sm.state == TD_ST_BOOT && sm.n_rejected == 1);

    /* crash recovery path: DRAW -> FAULT -> RECOVERY_RECONCILIATION -> QUARANTINE -> IDLE */
    sm.state = TD_ST_DRAW;
    CHECK(td_sm_go(&sm, TD_ST_FAULT) == 0 && td_sm_go(&sm, TD_ST_RECOVERY_RECONCILIATION) == 0);
    CHECK(td_sm_go(&sm, TD_ST_DRAW) == -1);
    CHECK(td_sm_go(&sm, TD_ST_QUARANTINE) == 0 && td_sm_go(&sm, TD_ST_IDLE) == 0);
    CHECK(td_state_str(TD_ST_RECOVERY_RECONCILIATION)[0] == 'R' && td_sm_is_safety(TD_ST_QUARANTINE) && !td_sm_is_safety(TD_ST_DRAW));
    TEST_MAIN_END("test_sm");
}
