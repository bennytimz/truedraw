/*
 * SR-003: loss of the safety authority. The interlock process is killed while the plunger is drawing.
 *   sh td_start.sh test /system/truedraw/bin/test_ilk_loss ; sh td_start.sh restart   (it leaves the interlock dead)
 * Expected: the controller notices on its next heartbeat (<= 100 ms) and stops the plant through /dev/arm (STOP
 * needs no permit), enters SAFE_STOP; every later motion command is refused by /dev/arm (permit check cannot reach
 * the interlock); after the operator ack the partial preparation is QUARANTINED. Run LAST: only td_start.sh can
 * restart a Zone A service with its security type.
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
done:
    printf("RESULT ilk_loss pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
