/*
 * Phase F on-target tests: gravimetric cross-check, journal durability/timing, certificate data.
 *   sh td_start.sh test /system/truedraw/bin/test_phase_f [G]
 * G-01..05  normal order: own tare (controller + interlock), cross-check PASS, certificate record complete,
 *           controller and interlock figures agree, density labelled ASSUMED, tolerance labelled.
 * G-10..13  foreign mass (+2.000 g SYNTHETIC) on the pan after tare: cross-check FAIL -> QUARANTINE, interlock
 *           TRIPPED (MASS), certificate records FAIL, never RELEASED.
 * G-20..21  journal: chain verifies; control-loop timing with journal writes off the loop.
 */
#include "td_target_test.h"

static void normal_cert(void)
{
    char rec[TD_JOURNAL_LINE + 128];
    snap_t s;
    int clean = clean_cell();
    int rc = submit_normal("ORD-G1");
    int rel = clean && wait_any("RELEASED", 60000, &s);
    check(rc == 0 && rel, "G-01", "normal order (with tare weighing) is RELEASED", "rc=%d state=%s last=\"%s\"", rc, st(&s), s.ctrl.last_event);
    int f = journal_find("ev=cert order=ORD-G1 ", NULL, rec, sizeof(rec));
    check(f == 0 && strstr(rec, " crosscheck=PASS") && strstr(rec, " rules=PASS") && strstr(rec, " identity=PASS") &&
          strstr(rec, " library=") && strstr(rec, " approved_by=PHARM-DEMO-01") && strstr(rec, " kit_diluent=NACL-0.9|LOT=SIM002") &&
          strstr(rec, " sw="), "G-02", "certificate record journaled with order, approvals, rules, identity, lots and versions", "rec=%s", f == 0 ? rec : "missing");
    long itare = kv_long(rec, "ilk_tare_ug"), inet = kv_long(rec, "ilk_net_ug"), dev = kv_long(rec, "deviation_ppm"),
         cdev = kv_long(rec, "ctrl_deviation_ppm"), ctare = kv_long(rec, "ctrl_tare_ug");
    check(itare > 19990000 && itare < 20010000 && ctare > 19990000 && ctare < 20010000 && inet > 49990000 && inet < 50010000,
          "G-03", "interlock and controller each MEASURED the tare (empty syringe ~20 g SYNTHETIC) and net ~50 g",
          "ilk_tare_ug=%ld ctrl_tare_ug=%ld ilk_net_ug=%ld", itare, ctare, inet);
    check(labs(dev) < 1000 && labs(cdev) < 1000 && labs(dev - cdev) < 400, "G-04",
          "independent figures agree: |deviation| < 0.1 % in both, |controller - interlock| < 0.04 % (scale noise)",
          "ilk_deviation_ppm=%ld ctrl_deviation_ppm=%ld", dev, cdev);
    check(strstr(rec, " density_ug_per_ul=1000 density_status=ASSUMED") && kv_long(rec, "tolerance_ppm") == 20000 &&
          kv_long(rec, "uncertainty_ug") == 4000, "G-05", "density labelled ASSUMED (1.000 g/mL); tolerance 2 % and uncertainty 4 mg recorded",
          "%s", "");
    wait_any("IDLE", 3000, &s);
}

static void mass_mismatch(void)
{
    char rec[TD_JOURNAL_LINE + 128];
    snap_t s0, s1;
    int clean = clean_cell();
    int rc = submit_normal("ORD-G10");
    int drew = clean && wait_any("DRAW", 30000, &s0);              /* after tare */
    tdctl(NULL, 0, "pan-load 2000000");                            /* +2.000 g foreign mass, SYNTHETIC */
    int q = drew && wait_any("QUARANTINE|RELEASED", 30000, &s1);
    check(rc == 0 && q && !strcmp(st(&s1), "QUARANTINE") && strstr(s1.ctrl.last_event, "cross-check FAIL"), "G-10",
          "foreign mass on the pan after tare: independent cross-check FAILS -> QUARANTINE (never RELEASED)",
          "state=%s last=\"%s\"", st(&s1), s1.ctrl.last_event);
    usleep(200000);
    s1 = snap();
    check(s1.ilk.ilk_state == TD_ILK_TRIPPED && (s1.ilk.reasons & TD_ILK_R_MASS), "G-11", "interlock TRIPPED on MASS",
          "ilk=%s reasons=0x%x", td_ilk_state_str(s1.ilk.ilk_state), s1.ilk.reasons);
    int f = journal_find("ev=cert order=ORD-G10 ", NULL, rec, sizeof(rec));
    long dev = kv_long(rec, "deviation_ppm");
    check(f == 0 && strstr(rec, " crosscheck=FAIL") && dev > 39000 && dev < 41000, "G-12",
          "certificate record shows crosscheck=FAIL with deviation ~ +4 % (2 g of 50 g)", "deviation_ppm=%ld rec=%.200s", dev, f == 0 ? rec : "missing");
    tdctl(NULL, 0, "pan-load 0");
    tdctl(NULL, 0, "ack OP-TEST");
    wait_any("IDLE", 3000, &s1);
    f = journal_find("ev=end order=ORD-G10 ", NULL, rec, sizeof(rec));
    check(f == 0 && strstr(rec, "outcome=QUARANTINED"), "G-13", "journal closes the order as QUARANTINED after operator ack", "rec=%.160s", f == 0 ? rec : "missing");
    clean_cell();
}

static void journal_timing(void)
{
    td_journal_t j;
    int r = td_journal_scan(&j, TD_VAR "/journal/controller.jnl");
    check(r == 0 && j.chain_ok && !j.open_order && j.n_records > 0, "G-20", "journal hash chain verifies end to end; no open order",
          "records=%" PRIu64 " chain_ok=%d bad_at=%" PRIu64 " open_order=%d", j.n_records, j.chain_ok, j.bad_at, j.open_order);
    snap_t s = snap();
    const td_ctrl_status_rep_t *c = &s.ctrl;
    check(s.ok && c->journal_errors == 0, "G-21", "control loop with journal writes OFF the loop (writer thread): timing since controller start",
          "period_ms=%" PRIu64 " ticks=%" PRIu64 " overruns=%" PRIu64 " max_late_us=%" PRIu64 " max_exec_us=%" PRIu64
          " hist[<50us,<100,<250,<500,<1ms,<2ms,<5ms,>=5ms]=%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
          " journal_records=%" PRIu64 " queue_max=%" PRIu64 " journal_errors=%" PRIu64,
          c->period_ns / MS, c->n_ticks, c->n_overruns, c->max_late_ns / 1000, c->max_exec_ns / 1000, c->late_hist[0], c->late_hist[1],
          c->late_hist[2], c->late_hist[3], c->late_hist[4], c->late_hist[5], c->late_hist[6], c->late_hist[7], c->journal_records,
          c->journal_queue_max, c->journal_errors);
}

int main(int argc, char **argv)
{
    tt_init(argc, argv);
    printf("phase_f policy=%d\n", g_policy);
    if (want("G")) { normal_cert(); mass_mismatch(); journal_timing(); }
    printf("RESULT phase_f pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
