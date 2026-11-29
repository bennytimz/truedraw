/*
 * SR-003: loss of the safety authority. The interlock process is killed while the plunger is drawing.
 *   sh td_start.sh test /system/truedraw/bin/test_ilk_loss
 * Expected: the controller notices on its next heartbeat (<= 100 ms) and stops the plant through /dev/arm (STOP
 * needs no permit), enters SAFE_STOP; no motion command reaches the plant; after the operator ack the partial
 * preparation is QUARANTINED (ILK-00..05).
 * Then availability (ILK-06..09): QNX SLM restarts the interlock (security type interlock_t). The new instance finds
 * the run marker of the dead one and starts TRIPPED (ILK_RESTARTED): it refuses to arm until a deliberate, logged
 * operator reset; after the reset a fresh order runs to RELEASED without restarting the cell.
 * Needs the cell started with TD_SUPERVISOR=slm (the default). Run LAST.
 */
#include "td_target_test.h"

int main(int argc, char **argv)
{
    tt_init(argc, argv);
    char out[1024];
    snap_t s0, s1;
    int clean = clean_cell();
    check(clean, "ILK-00", "precondition: clean cell", "%s", "");
    if (!clean) goto done;
    int rc = submit_normal("ORD-ILK");
    int reached = wait_any("DRAW", 30000, &s0);
    check(rc == 0 && reached && s0.ilk.ilk_state == TD_ILK_ARMED, "ILK-01", "valid order reaches DRAW with the interlock ARMED", "rc=%d state=%s", rc, st(&s0));
    if (!reached) goto done;
    uint64_t pend = td_now_ns() + 5000 * MS;
    do { s0 = snap(); if (s0.arm.plunger_active) break; usleep(5000); } while (td_now_ns() < pend);
    usleep(150000);
    s0 = snap();
    uint64_t t_kill = td_now_ns();
    run(out, sizeof(out), "slay -s KILL interlock 2>&1");
    /* controller must stop the plant on its own */
    td_arm_dev_status_t a;
    uint64_t end = td_now_ns() + 2000 * MS;
    int stopped = 0;
    do { memset(&a, 0, sizeof(a)); if (arm_status(&a) == 0 && !a.moving && !a.plunger_active) { stopped = 1; break; } usleep(5000); } while (td_now_ns() < end);
    uint64_t t_stop = td_now_ns();
    check(s0.arm.plunger_active && stopped, "ILK-02", "interlock killed mid-draw: the controller stops the plunger itself (no safety authority = no motion)",
          "plunger_before=%u stop_ms<=%" PRIu64 " syringe_ul=%d", s0.arm.plunger_active, (t_stop - t_kill) / MS, a.syringe_ul);
    int ss = wait_any("SAFE_STOP|QUARANTINE", 2000, &s1);
    check(ss && strstr(s1.ctrl.last_event, "interlock"), "ILK-03", "controller enters SAFE_STOP citing the lost interlock", "state=%s last=\"%s\"", st(&s1), s1.ctrl.last_event);
    uint64_t m0 = s1.arm.plant_motion_cmds;
    sleep(2);
    s1 = snap();
    check(s1.arm.plant_motion_cmds == m0 && !s1.arm.moving, "ILK-04", "no motion command reaches the plant afterwards (2 s)", "plant_motion %" PRIu64 "->%" PRIu64,
          (uint64_t)m0, (uint64_t)s1.arm.plant_motion_cmds);
    tdctl(out, sizeof(out), "ack OP-TEST");
    int q = wait_any("QUARANTINE", 3000, &s1);
    check(q, "ILK-05", "after operator ack the partial preparation is QUARANTINED (never resumed)", "state=%s last=\"%s\"", st(&s1), s1.ctrl.last_event);

    /* ---- availability: supervised restart of the safety authority ---- */
    snap_t k;
    int back = 0;
    uint64_t rend = td_now_ns() + 10000 * MS;
    do { k = snap(); if (k.ok && k.ilk.ilk_state == TD_ILK_TRIPPED && (k.ilk.reasons & TD_ILK_R_RESTARTED)) { back = 1; break; } usleep(20000); } while (td_now_ns() < rend);
    char rs[160];
    check(back, "ILK-06", "QNX SLM restarts the interlock; the new instance starts TRIPPED (ILK_RESTARTED), not INHIBITED",
          "back_after_ms=%" PRIu64 " state=%s reasons=%s", (td_now_ns() - t_kill) / MS, td_ilk_state_str(k.ilk.ilk_state), td_ilk_reason_str(k.ilk.reasons, rs, sizeof(rs)));
    if (!back) goto done;

    /* without the reset: a fresh valid order must not get a permit or any motion */
    for (int i = 0; i < 3; i++) { k = snap(); if (td_sm_is_safety(k.ctrl.state)) { tdctl(NULL, 0, "ack OP-TEST"); usleep(300000); } else break; }
    tdctl(NULL, 0, "plant-reset");
    tdctl(NULL, 0, "kit '" BC_CEF "' '" BC_NACL "'");
    int idle = wait_any("IDLE", 5000, &k);
    uint64_t arms0 = k.ilk.n_arms, mot0 = k.arm.plant_motion_cmds;
    rc = submit_normal("ORD-ILK-NORESET");
    int moved = 0;
    uint64_t wend = td_now_ns() + 4000 * MS;
    do { k = snap(); if (k.arm.plant_motion_cmds != mot0 || k.ilk.ilk_state == TD_ILK_ARMED) { moved = 1; break; } usleep(10000); } while (td_now_ns() < wend);
    check(idle && !moved && k.ilk.n_arms == arms0 && k.ilk.ilk_state == TD_ILK_TRIPPED, "ILK-07",
          "before the operator reset, a valid order gets no permit and no motion (restarted interlock stays TRIPPED)",
          "idle=%d submit_rc=%d ilk=%s n_arms %" PRIu64 "->%" PRIu64 " plant_motion %" PRIu64 "->%" PRIu64 " ctrl=%s",
          idle, rc, td_ilk_state_str(k.ilk.ilk_state), arms0, k.ilk.n_arms, mot0, (uint64_t)k.arm.plant_motion_cmds, st(&k));

    /* deliberate, logged reset by the operator -> INHIBITED (never straight to ARMED) */
    for (int i = 0; i < 3; i++) { k = snap(); if (td_sm_is_safety(k.ctrl.state)) { tdctl(NULL, 0, "ack OP-TEST"); usleep(300000); } else break; }
    int rr = tdctl(out, sizeof(out), "reset OP-TEST");
    k = snap();
    check(rr == 0 && k.ilk.ilk_state == TD_ILK_INHIBITED, "ILK-08", "operator reset (logged, operator id) returns the restarted interlock to INHIBITED", "rc=%d state=%s", rr, td_ilk_state_str(k.ilk.ilk_state));

    /* full recovery without restarting the cell: controller, rule engine and /dev/arm reconnect to the new interlock */
    int clean2 = clean_cell();
    rc = submit_normal("ORD-ILK-AFTER");
    int rel = clean2 && wait_any("RELEASED", 60000, &k);
    check(rc == 0 && rel, "ILK-09", "after the reset a fresh order is RELEASED (controller, rules and /dev/arm reconnected; no cell restart)",
          "clean=%d rc=%d state=%s last=\"%s\"", clean2, rc, st(&k), k.ctrl.last_event);
done:
    printf("RESULT ilk_loss pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
