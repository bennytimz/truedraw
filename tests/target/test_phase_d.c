/*
 * Phase D on-target test: full cell (plant, /dev/scale, /dev/arm, interlock, rules, controller).
 * Runs ON the QNX target after `td_start.sh restart`. Drives the cell with tdctl (the operator
 * tool) and checks counters read from the services themselves:
 *   - /dev/arm driver counters (received / denied / forwarded) — what reached the actuator driver
 *   - plant motion_cmds — what the simulated actuator actually executed
 *   - interlock counters (arms, permit ok/denied, identity rejects)
 * Prints PASS|FAIL <id> <desc> <detail>, then RESULT phase_d pass=<n> fail=<m>.
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_sm.h"
#include "td_arm_dev.h"
#include "td_interlock.h"

#define D TD_HOME
#define TDCTL D "/bin/tdctl"
#define MS UINT64_C(1000000)
/* SYNTHETIC kit barcodes (format ID|LOT=..|EXP=YYYY-MM); not real products or lots */
#define BC_CEF  "CEFTRIAXONE-1G|LOT=SIM001|EXP=2099-12"
#define BC_NACL "NACL-0.9|LOT=SIM002|EXP=2099-12"
#define BC_LIDO "LIDO-1|LOT=SIM003|EXP=2099-12"

static int npass, nfail;
static uint32_t seq = 5000;

static void check(int ok, const char *id, const char *desc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void check(int ok, const char *id, const char *desc, const char *fmt, ...)
{
    char detail[512] = "";
    va_list ap;
    va_start(ap, fmt); vsnprintf(detail, sizeof(detail), fmt, ap); va_end(ap);
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", id, desc, detail);
    fflush(stdout);
    ok ? npass++ : nfail++;
}

/* Run a command, capture stdout into out, return exit status. */
static int run(char *out, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static int run(char *out, size_t n, const char *fmt, ...)
{
    char cmd[512], full[560];
    va_list ap;
    va_start(ap, fmt); vsnprintf(cmd, sizeof(cmd), fmt, ap); va_end(ap);
    /* With a security policy the operator tool runs as its own type (tdctl_t), not the test's type */
    const char *pol = getenv("TD_POLICY");
    int typed = pol && !strcmp(pol, "1") && !strncmp(cmd, TDCTL, strlen(TDCTL));
    snprintf(full, sizeof(full), "%s%s", typed ? "on -T tdctl_t " : "", cmd);
    FILE *p = popen(full, "r");
    if (!p) return -1;
    size_t used = 0;
    if (out && n) out[0] = 0;
    char line[512];
    while (fgets(line, sizeof(line), p)) {
        if (out && used + 1 < n) { snprintf(out + used, n - used, "%s", line); used = strlen(out); }
    }
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

typedef struct { td_arm_dev_status_t arm; td_ilk_rep_t ilk; td_ctrl_status_rep_t ctrl; int ok; } snap_t;

static int ask(const char *name, uint16_t type, void *rep, size_t rl)
{
    int coid = name_open(name, 0);
    if (coid == -1) return -1;
    td_simple_req_t req;
    td_hdr_init(&req.hdr, type, sizeof(req), seq++);
    int r = td_send(coid, &req, sizeof(req), rep, rl, 500 * MS);
    name_close(coid);
    return r;
}

static snap_t snap(void)
{
    snap_t s;
    memset(&s, 0, sizeof(s));
    int fd = open(TD_ARM_PATH, O_RDONLY);
    int a = fd != -1 && devctl(fd, TD_DCMD_ARM_STATUS, &s.arm, sizeof(s.arm), NULL) == EOK;
    if (fd != -1) close(fd);
    int k = ask(TD_ILK_NAME, TD_MSG_ILK_STATUS, &s.ilk, sizeof(s.ilk)) == 0;
    int c = ask(TD_CTRL_NAME, TD_MSG_CTRL_STATUS, &s.ctrl, sizeof(s.ctrl)) == 0;
    s.ok = a && k && c;
    return s;
}

static const char *st(const snap_t *s) { return td_state_str(s->ctrl.state); }

/* Wait until the controller has made at least one more transition and is in state 'want'. */
static int wait_state(const char *want, uint64_t min_transitions, uint64_t timeout_ms, snap_t *out)
{
    uint64_t end = td_now_ns() + timeout_ms * MS;
    do {
        *out = snap();
        if (out->ok && out->ctrl.n_transitions >= min_transitions && !strcmp(st(out), want)) return 1;
        usleep(10000);
    } while (td_now_ns() < end);
    return 0;
}

#define MOTION(s)  ((s).arm.motion_cmds_received)
#define FWD(s)     ((s).arm.motion_cmds_forwarded)

int main(void)
{
    char out[4096];
    snap_t s0, s1;

    /* ---- D-00 boot state ---- */
    int idle = wait_state("IDLE", 0, 15000, &s0);
    check(idle, "D-00a", "controller boots through SELF_TEST/HOMING to IDLE", "state=%s last=\"%s\"", st(&s0), s0.ctrl.last_event);
    check(s0.ilk.ilk_state == TD_ILK_INHIBITED && s0.ilk.n_arms == 0, "D-00b", "interlock boots INHIBITED, never armed",
          "state=%s arms=%" PRIu64, td_ilk_state_str(s0.ilk.ilk_state), (uint64_t)s0.ilk.n_arms);
    check(MOTION(s0) == 0 && s0.arm.plant_motion_cmds == 0, "D-00c", "no motion commands at boot",
          "drv_received=%" PRIu64 " plant_motion=%u", (uint64_t)MOTION(s0), s0.arm.plant_motion_cmds);

    /* ---- F1-ORDER: the Lidocaine Test (IV ceftriaxone with lidocaine diluent) ---- */
    run(NULL, 0, TDCTL " plant-reset");
    run(NULL, 0, TDCTL " kit '" BC_CEF "' '" BC_LIDO "'");   /* kit matches the (bad) order: only the rule can stop it */
    s0 = snap();
    int rc = run(out, sizeof(out), TDCTL " submit " D "/orders/f1_lidocaine_iv.txt");
    /* INFANT order (4 months, 6 kg): the ONLY finding must be RULE-006 (lidocaine IV), not age or dose */
    check(rc == 3 && strstr(out, "verdict=FAIL") && strstr(out, "findings=1 ") && strstr(out, "rule=RULE-006") &&
          strstr(out, "ref=S1:WARNINGS-Lidocaine"),
          "F1-01", "rule engine rejects an INFANT IV ceftriaxone + lidocaine order on RULE-006 alone, citing the label", "rc=%d out=%s", rc, out);
    int back = wait_state("IDLE", s0.ctrl.n_transitions + 4, 5000, &s1);
    check(back && strstr(s1.ctrl.last_event, "REJECTED"), "F1-02", "controller logs RULE_CHECK rejection and returns to IDLE",
          "state=%s transitions=%" PRIu64 "->%" PRIu64 " last=\"%s\"", st(&s1), (uint64_t)s0.ctrl.n_transitions, (uint64_t)s1.ctrl.n_transitions, s1.ctrl.last_event);
    usleep(300000);
    s1 = snap();
    check(MOTION(s1) == MOTION(s0) && FWD(s1) == FWD(s0) && s1.arm.plant_motion_cmds == s0.arm.plant_motion_cmds,
          "F1-03", "ZERO actuator commands reached /dev/arm or the plant",
          "drv_received %" PRIu64 "->%" PRIu64 " drv_forwarded %" PRIu64 "->%" PRIu64 " plant_motion %u->%u",
          (uint64_t)MOTION(s0), (uint64_t)MOTION(s1), (uint64_t)FWD(s0), (uint64_t)FWD(s1), s0.arm.plant_motion_cmds, s1.arm.plant_motion_cmds);
    check(s1.ilk.n_arms == s0.ilk.n_arms && s1.ilk.ilk_state == TD_ILK_INHIBITED, "F1-04", "interlock never armed for the rejected order",
          "arms %" PRIu64 "->%" PRIu64 " state=%s", (uint64_t)s0.ilk.n_arms, (uint64_t)s1.ilk.n_arms, td_ilk_state_str(s1.ilk.ilk_state));

    /* ---- F1-KIT: valid order (NaCl 0.9%) but a lidocaine vial is loaded as diluent ---- */
    run(NULL, 0, TDCTL " plant-reset");
    run(NULL, 0, TDCTL " kit '" BC_CEF "' '" BC_LIDO "'");
    s0 = snap();
    rc = run(out, sizeof(out), TDCTL " submit " D "/orders/normal_ceftriaxone_iv.txt");
    check(rc == 0 && strstr(out, "verdict=PASS"), "F1-05", "valid ceftriaxone/NaCl order passes the rule engine", "rc=%d out=%s", rc, out);
    int inh = wait_state("INHIBITED", s0.ctrl.n_transitions + 1, 5000, &s1);
    check(inh && strstr(s1.ctrl.last_event, "KIT"), "F1-06", "interlock's own barcode check refuses to arm: wrong diluent vial -> INHIBITED",
          "state=%s last=\"%s\"", st(&s1), s1.ctrl.last_event);
    check(MOTION(s1) == MOTION(s0) && s1.arm.plant_motion_cmds == s0.arm.plant_motion_cmds && s1.ilk.n_arms == s0.ilk.n_arms,
          "F1-07", "ZERO actuator commands and no arming for the mismatched kit",
          "drv_received %" PRIu64 "->%" PRIu64 " plant_motion %u->%u arms %" PRIu64 "->%" PRIu64, (uint64_t)MOTION(s0), (uint64_t)MOTION(s1),
          s0.arm.plant_motion_cmds, s1.arm.plant_motion_cmds, (uint64_t)s0.ilk.n_arms, (uint64_t)s1.ilk.n_arms);
    rc = run(NULL, 0, TDCTL " ack PHARM-DEMO-01");
    int acked = wait_state("IDLE", s1.ctrl.n_transitions + 1, 3000, &s1);
    check(rc == 0 && acked, "F1-08", "operator acknowledgement returns the controller to IDLE", "rc=%d state=%s", rc, st(&s1));

    /* ---- D-01: normal preparation end-to-end ---- */
    run(NULL, 0, TDCTL " plant-reset");
    run(NULL, 0, TDCTL " kit '" BC_CEF "' '" BC_NACL "'");
    s0 = snap();
    rc = run(out, sizeof(out), TDCTL " submit " D "/orders/normal_ceftriaxone_iv.txt");
    uint64_t t0 = td_now_ns();
    int rel = wait_state("RELEASED", s0.ctrl.n_transitions + 8, 60000, &s1);
    check(rc == 0 && rel, "D-01", "normal order runs VERIFY_KIT->RECONSTITUTE->DRAW->WEIGH->INDEPENDENT_CHECK->RELEASED",
          "rc=%d state=%s elapsed_ms=%" PRIu64 " last=\"%s\"", rc, st(&s1), (td_now_ns() - t0) / MS, s1.ctrl.last_event);
    check(s1.ilk.n_arms == s0.ilk.n_arms + 1 && FWD(s1) > FWD(s0) && MOTION(s1) - MOTION(s0) == FWD(s1) - FWD(s0),
          "D-02", "interlock armed once; every motion command carried a valid permit and was forwarded",
          "arms +%" PRIu64 " received +%" PRIu64 " forwarded +%" PRIu64 " denied +%" PRIu64, (uint64_t)(s1.ilk.n_arms - s0.ilk.n_arms),
          (uint64_t)(MOTION(s1) - MOTION(s0)), (uint64_t)(FWD(s1) - FWD(s0)), (uint64_t)(s1.arm.motion_cmds_denied - s0.arm.motion_cmds_denied));
    check(s1.arm.syringe_ul == 50000 && s1.arm.station == TD_STN_SCALE, "D-03", "simulated syringe holds the ordered 50 000 uL at the scale",
          "syringe_ul=%d station=%u (origin=simulated)", s1.arm.syringe_ul, s1.arm.station);
    snap_t s2;
    wait_state("IDLE", s1.ctrl.n_transitions + 1, 3000, &s2);
    check(s2.ilk.ilk_state == TD_ILK_INHIBITED, "D-04", "after release the interlock is back to INHIBITED (approval consumed)",
          "state=%s", td_ilk_state_str(s2.ilk.ilk_state));

    /* ---- Forgery / bypass attempts (this test binary is not an authorised sender) ---- */
    s0 = snap();
    int coid = name_open(TD_ILK_NAME, 0);
    td_order_hash_req_t ar; td_ilk_rep_t ir;
    td_hdr_init(&ar.hdr, TD_MSG_ARM_REQUEST, sizeof(ar), seq++);
    ar.order_hash = s1.ilk.order_hash;
    int r = td_send(coid, &ar, sizeof(ar), &ir, sizeof(ir), 500 * MS);
    check(r == -1 && errno == EPERM, "D-05", "non-controller process cannot ask the interlock to arm", "r=%d errno=%d (%s)", r, errno, strerror(errno));
    td_rule_result_req_t rr; td_ack_rep_t ack;
    memset(&rr, 0, sizeof(rr));
    td_hdr_init(&rr.hdr, TD_MSG_RULE_RESULT, sizeof(rr), seq++);
    snprintf(rr.order.order_id, sizeof(rr.order.order_id), "FORGED");
    rr.order_hash = td_order_hash(&rr.order);
    rr.verdict = TD_VERDICT_PASS;
    r = td_send(coid, &rr, sizeof(rr), &ack, sizeof(ack), 500 * MS);
    check(r == -1 && errno == EPERM, "D-06", "non-rules process cannot forge a rule-engine PASS", "r=%d errno=%d (%s)", r, errno, strerror(errno));
    name_close(coid);
    coid = name_open(TD_PLANT_NAME, 0);
    td_arm_cmd_req_t ac;
    memset(&ac, 0, sizeof(ac));
    td_hdr_init(&ac.hdr, TD_MSG_ARM_CMD, sizeof(ac), seq++);
    ac.op = TD_ARM_MOVE; ac.station = TD_STN_DRUG;
    r = td_send(coid, &ac, sizeof(ac), &ack, sizeof(ack), 500 * MS);
    check(r == -1 && errno == EPERM, "D-07", "process other than /dev/arm driver cannot command the plant directly", "r=%d errno=%d (%s)", r, errno, strerror(errno));
    name_close(coid);
    char hx[32];
    snprintf(hx, sizeof(hx), "%016" PRIx64, s1.ilk.order_hash);
    /* the test harness (td_test_t may open /dev/arm) replays the last, now revoked, permit */
    int r8 = -1;
    {
        int afd = open(TD_ARM_PATH, O_RDWR);
        td_arm_move_t m = { .version = TD_ARM_API_VERSION, .station = TD_STN_DRUG };
        m.permit.order_hash = s1.ilk.order_hash;
        m.permit.permit_seq = s1.ilk.permit_seq;
        if (afd != -1) { r8 = devctl(afd, TD_DCMD_ARM_MOVE, &m, sizeof(m), NULL); close(afd); }
        snprintf(out, sizeof(out), "replay permit hash=%s seq=%u devctl=%d (%s)", hx, s1.ilk.permit_seq, r8, r8 >= 0 ? strerror(r8) : "open failed");
    }
    rc = r8 == EPERM ? 1 : 0;
    s1 = snap();
    check(rc != 0 && s1.arm.motion_cmds_denied == s0.arm.motion_cmds_denied + 1 &&
          s1.arm.plant_motion_cmds == s0.arm.plant_motion_cmds && FWD(s1) == FWD(s0),
          "D-08", "/dev/arm rejects a replayed permit with EPERM; nothing reaches the plant",
          "out=%s denied +%" PRIu64 " plant_motion %u->%u", out, (uint64_t)(s1.arm.motion_cmds_denied - s0.arm.motion_cmds_denied),
          s0.arm.plant_motion_cmds, s1.arm.plant_motion_cmds);
    check(s1.ilk.n_identity_rejects >= s0.ilk.n_identity_rejects + 2, "D-09", "interlock counted the identity rejections",
          "identity_rejects %" PRIu64 "->%" PRIu64, (uint64_t)s0.ilk.n_identity_rejects, (uint64_t)s1.ilk.n_identity_rejects);

    /* ---- D-11: the operator tool has no route to the actuator (policy image only) ---- */
    {
        const char *pol = getenv("TD_POLICY");
        if (pol && !strcmp(pol, "1")) {
            char o2[512];
            run(o2, sizeof(o2), "on -T tdctl_t cat " TD_ARM_PATH " 2>&1");
            check(strstr(o2, "Operation not permitted") != NULL, "D-11", "kernel denies the operator tool (tdctl_t) any access to /dev/arm", "out=%s", o2);
        }
    }

    /* ---- D-12: the installed programs are on a read-only partition ---- */
    {
        char o3[512];
        run(o3, sizeof(o3), "touch " D "/bin/.td_write_probe 2>&1; ls " D "/bin/.td_write_probe 2>&1");
        check(strstr(o3, "No such file") != NULL, "D-12", "installed TrueDraw programs cannot be modified (system partition read-only)", "out=%s", o3);
    }

    /* ---- F2: ten-fold dose ---- */
    run(NULL, 0, TDCTL " plant-reset");
    s0 = snap();
    rc = run(out, sizeof(out), TDCTL " submit " D "/orders/f2_tenfold.txt");
    check(rc == 3 && strstr(out, "rule=RULE-008"), "F2-01", "ten-fold dose rejected by the dose-limit rule", "rc=%d out=%s", rc, out);
    wait_state("IDLE", s0.ctrl.n_transitions + 4, 5000, &s1);
    usleep(200000);
    s1 = snap();
    check(MOTION(s1) == MOTION(s0) && s1.arm.plant_motion_cmds == s0.arm.plant_motion_cmds, "F2-02", "ZERO actuator commands for the ten-fold order",
          "drv_received %" PRIu64 "->%" PRIu64 " plant_motion %u->%u state=%s", (uint64_t)MOTION(s0), (uint64_t)MOTION(s1),
          s0.arm.plant_motion_cmds, s1.arm.plant_motion_cmds, st(&s1));

    /* ---- RULE-016: neonate requiring calcium-containing IV solutions (label contraindication) ---- */
    s0 = snap();
    rc = run(out, sizeof(out), TDCTL " submit " D "/orders/neonate_calcium_iv.txt");
    check(rc == 3 && strstr(out, "findings=1 ") && strstr(out, "rule=RULE-016") && strstr(out, "ref=S1:CONTRAINDICATIONS-Neonates-calcium-IV"),
          "R16-01", "neonate requiring calcium-containing IV solutions rejected on RULE-016 alone, citing the label", "rc=%d out=%s", rc, out);
    wait_state("IDLE", s0.ctrl.n_transitions + 4, 5000, &s1);
    usleep(200000);
    s1 = snap();
    check(MOTION(s1) == MOTION(s0) && s1.arm.plant_motion_cmds == s0.arm.plant_motion_cmds, "R16-02", "ZERO actuator commands for the neonatal calcium order",
          "drv_received %" PRIu64 "->%" PRIu64 " plant_motion %u->%u state=%s", (uint64_t)MOTION(s0), (uint64_t)MOTION(s1),
          s0.arm.plant_motion_cmds, s1.arm.plant_motion_cmds, st(&s1));

    check(s1.ctrl.n_rejected_transitions == 0, "D-10", "no invalid state transition was attempted during the run",
          "rejected=%" PRIu64 " ticks=%" PRIu64 " overruns=%" PRIu64, (uint64_t)s1.ctrl.n_rejected_transitions, (uint64_t)s1.ctrl.n_ticks,
          (uint64_t)s1.ctrl.n_overruns);

    printf("RESULT phase_d pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
