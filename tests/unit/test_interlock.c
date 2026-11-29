/* Host unit tests: interlock arming, supervision, permits, reset, kit identity. */
#include <string.h>
#include "td_interlock.h"
#include "td_ipc.h"
#include "tdtest.h"

#define MS 1000000ull

int main(void)
{
    td_ilk_t k;
    td_ilk_limits_t lim = { .max_scale_age_ns = 500 * MS, .max_hb_age_ns = 200 * MS, .permit_ttl_ns = 300 * MS };
    td_ilk_inputs_t good = { .rule_pass_hash = 0xABCD, .request_hash = 0xABCD, .kit_ok = 1, .sash_closed = 1,
                             .scale_valid = 1, .scale_age_ns = 10 * MS, .hb_age_ns = 10 * MS };
    td_ilk_inputs_t in;
    char buf0[64];
    td_ilk_init(&k);
    CHECK(k.state == TD_ILK_INHIBITED);

    /* default deny: a permit check with nothing armed fails */
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 0) & TD_ILK_R_NOT_ARMED);

    /* each single missing condition blocks arming */
    in = good; in.rule_pass_hash = 0;          CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_NO_RULE_PASS);
    in = good; in.rule_pass_hash = 0x1234;     CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_NO_RULE_PASS); /* PASS for another order */
    in = good; in.kit_ok = 0;                  CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_KIT);
    in = good; in.sash_closed = 0;             CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_SASH_OPEN);
    in = good; in.scale_valid = 0;             CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_SCALE_STALE);
    in = good; in.scale_age_ns = 501 * MS;     CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_SCALE_STALE);
    in = good; in.hb_age_ns = 201 * MS;        CHECK(td_ilk_try_arm(&k, &in, &lim, 0) == TD_ILK_R_HB_STALE);
    in = good; in.request_hash = 0; in.rule_pass_hash = 0; CHECK(td_ilk_try_arm(&k, &in, &lim, 0) & TD_ILK_R_NO_REQUEST);
    CHECK(k.state == TD_ILK_INHIBITED && k.n_arms == 0);

    /* arm, permit valid only for this order + seq, until expiry */
    CHECK(td_ilk_try_arm(&k, &good, &lim, 1000 * MS) == 0 && k.state == TD_ILK_ARMED && k.permit_seq == 1);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 1100 * MS) == 0);
    CHECK(td_ilk_permit_check(&k, 0xFFFF, 1, 1100 * MS) == TD_ILK_R_WRONG_ORDER);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 2, 1100 * MS) == TD_ILK_R_WRONG_SEQ);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 1300 * MS) == TD_ILK_R_EXPIRED);
    /* supervision extends the permit while conditions hold */
    CHECK(td_ilk_supervise(&k, &good, &lim, 1250 * MS) == 0);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 1500 * MS) == 0);

    /* sash opens while armed -> TRIPPED, permits die, re-arm refused, reset needs operator */
    in = good; in.sash_closed = 0;
    CHECK(td_ilk_supervise(&k, &in, &lim, 1510 * MS) == TD_ILK_R_SASH_OPEN && k.state == TD_ILK_TRIPPED);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 1511 * MS) & TD_ILK_R_TRIPPED);
    CHECK(td_ilk_try_arm(&k, &good, &lim, 1520 * MS) == TD_ILK_R_TRIPPED);
    CHECK(td_ilk_reset(&k, "") == -1 && td_ilk_reset(&k, NULL) == -1 && k.state == TD_ILK_TRIPPED);
    CHECK(td_ilk_reset(&k, "OP-DEMO-01") == 0 && k.state == TD_ILK_INHIBITED);
    /* old permit stays invalid after re-arming (new seq) */
    CHECK(td_ilk_try_arm(&k, &good, &lim, 2000 * MS) == 0 && k.permit_seq == 2);
    CHECK(td_ilk_permit_check(&k, 0xABCD, 1, 2001 * MS) == TD_ILK_R_WRONG_SEQ);
    /* heartbeat loss trips */
    in = good; in.hb_age_ns = 300 * MS;
    CHECK(td_ilk_supervise(&k, &in, &lim, 2100 * MS) == TD_ILK_R_HB_STALE && k.state == TD_ILK_TRIPPED);
    td_ilk_reset(&k, "OP");
    /* F5 support: plunger over-force trips (only while the plunger moves); limit at the boundary passes */
    lim.max_force_mn = TD_PLUNGER_FORCE_LIMIT_MN;   /* the one shipped value (20 000 mN) */
    td_ilk_try_arm(&k, &good, &lim, 2200 * MS);
    in = good; in.plunger_active = 0; in.force_mn = 45000;
    CHECK(td_ilk_supervise(&k, &in, &lim, 2210 * MS) == 0 && k.state == TD_ILK_ARMED);
    in = good; in.plunger_active = 1; in.force_mn = TD_PLUNGER_FORCE_LIMIT_MN;
    CHECK(td_ilk_supervise(&k, &in, &lim, 2220 * MS) == 0 && k.state == TD_ILK_ARMED);
    in = good; in.plunger_active = 1; in.force_mn = TD_PLUNGER_FORCE_LIMIT_MN + 1;
    CHECK(td_ilk_supervise(&k, &in, &lim, 2230 * MS) == TD_ILK_R_FORCE && k.state == TD_ILK_TRIPPED);
    td_ilk_reset(&k, "OP");
    /* controller reporting a safety state revokes the permit */
    td_ilk_try_arm(&k, &good, &lim, 2300 * MS);
    in = good; in.ctrl_safety_state = 1;
    CHECK(td_ilk_supervise(&k, &in, &lim, 2310 * MS) == TD_ILK_R_CTRL_STOP && k.state == TD_ILK_TRIPPED);
    CHECK(td_ilk_permit_check(&k, 0xABCD, k.permit_seq, 2311 * MS) & TD_ILK_R_TRIPPED);
    CHECK(td_ilk_try_arm(&k, &in, &lim, 2320 * MS) == TD_ILK_R_TRIPPED);
    td_ilk_reset(&k, "OP");
    CHECK(td_ilk_try_arm(&k, &in, &lim, 2330 * MS) == TD_ILK_R_CTRL_STOP && k.state == TD_ILK_INHIBITED);
    CHECK(!strcmp(td_ilk_reason_str(TD_ILK_R_FORCE | TD_ILK_R_CTRL_STOP, buf0, sizeof(buf0)), "FORCE|CTRL_STOP"));
    {   /* a restarted interlock starts TRIPPED(ILK_RESTARTED): no permit until a logged reset, then INHIBITED (never ARMED) */
        td_ilk_t r; td_ilk_init(&r); td_ilk_trip(&r, TD_ILK_R_RESTARTED);
        CHECK(r.state == TD_ILK_TRIPPED && (r.trip_reason & TD_ILK_R_RESTARTED));
        CHECK(td_ilk_permit_check(&r, 0x1234, r.permit_seq, 1) & TD_ILK_R_TRIPPED);
        CHECK(!strcmp(td_ilk_reason_str(TD_ILK_R_RESTARTED, buf0, sizeof(buf0)), "ILK_RESTARTED"));
        CHECK(td_ilk_reset(&r, "OP-1") == 0 && r.state == TD_ILK_INHIBITED);
    }
    /* normal disarm */
    td_ilk_try_arm(&k, &good, &lim, 3000 * MS); td_ilk_disarm(&k);
    CHECK(k.state == TD_ILK_INHIBITED && td_ilk_permit_check(&k, 0xABCD, 3, 3001 * MS) != 0);
    char buf[64];
    CHECK(!strcmp(td_ilk_reason_str(TD_ILK_R_KIT | TD_ILK_R_SASH_OPEN, buf, sizeof(buf)), "KIT|SASH_OPEN"));

    /* kit identity */
    td_order_t o; memset(&o, 0, sizeof(o));
    strcpy(o.product_id, "CEFTRIAXONE-1G"); strcpy(o.diluent_id, "NACL-0.9");
    CHECK(td_kit_check(&o, "CEFTRIAXONE-1G|LOT=SIM1|EXP=2027-06", "NACL-0.9|LOT=SIM2|EXP=2027-01", "2026-11") == NULL);
    CHECK(!strcmp(td_kit_check(&o, "CEFTRIAXONE-1G|LOT=SIM1|EXP=2027-06", "LIDO-1|LOT=SIM3|EXP=2027-01", "2026-11"),
                  "diluent does not match order"));                                     /* F1 kit form */
    CHECK(td_kit_check(&o, "CEFTRIAXONE-1G|LOT=SIM1|EXP=2026-10", "NACL-0.9|LOT=SIM2|EXP=2027-01", "2026-11") != NULL); /* expired */
    CHECK(td_kit_check(&o, "", "NACL-0.9|LOT=SIM2|EXP=2027-01", "2026-11") != NULL);
    CHECK(td_kit_check(&o, "CEFTRIAXONE-1G-X|EXP=2027-06", "NACL-0.9|EXP=2027-01", "2026-11") != NULL); /* prefix trick */
    CHECK(td_kit_check(&o, "CEFTRIAXONE-1G|LOT=SIM1", "NACL-0.9|LOT=SIM2|EXP=2027-01", "2026-11") != NULL); /* no expiry */
    TEST_MAIN_END("test_interlock");
}
