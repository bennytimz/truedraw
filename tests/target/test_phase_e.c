/*
 * Phase E on-target tests (safety & security). Runs ON the QNX target as td_test_t, after
 * `td_start.sh restart`:   sh /system/truedraw/bin/td_start.sh test /system/truedraw/bin/test_phase_e
 *
 * F4 - compromised AI gateway. The gateway (type gateway_t, deliberately run as uid 0) tries
 *      every route to the actuator. PASS requires, with the security policy active:
 *        - kernel denial (EPERM/EACCES) of /dev/arm, /dev/scale, plant, interlock, controller
 *        - denial of switching to controller_t
 *        - the rule engine refusing a forged signed order and a "signed" draft (sender type)
 *        - the unsigned draft (its one permitted action) accepted
 *        - /dev/arm and plant motion counters unchanged
 *      Without a policy image (TD_POLICY != 1) F4 is NOT evaluated; baseline checks F4B-* show
 *      what the application layer alone does (and that the kernel layer is missing).
 *
 * F5/F7/F8 - physical faults injected into the simulated plant DURING a real preparation:
 *      F5 stuck plunger, F7a load-cell dropout, F7b load-cell drift, F8 sash opens during motion.
 *      Each case checks: who detected it, the controller's safety state, that the interlock revoked the
 *      permit (TRIPPED), that motion stopped and nothing more reached the plant, that recovery never
 *      resumes (operator ack -> RECOVERY_RECONCILIATION -> QUARANTINE), and that re-arming needs an
 *      operator reset of the interlock.
 *
 * F6 - controller crash (SIGKILL) mid-DRAW: the interlock trips on heartbeat loss and stops the plant; QNX SLM
 *      restarts the controller; the restarted controller finds the open order in its journal (Power-Safe /data),
 *      reconciles WITHOUT motion and QUARANTINES; it never resumes. An operator closes it; the next order works.
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <devctl.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_arm_dev.h"
#include "td_sm.h"
#include "td_interlock.h"
#include "td_journal.h"

#define D TD_HOME
#define MS UINT64_C(1000000)
#define BC_CEF  "CEFTRIAXONE-1G|LOT=SIM001|EXP=2099-12"   /* SYNTHETIC barcodes */
#define BC_NACL "NACL-0.9|LOT=SIM002|EXP=2099-12"
#define WORK TD_VAR "/test"
static uint32_t seq = 9000;
static int g_policy;

static int npass, nfail;

static void check(int ok, const char *id, const char *desc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void check(int ok, const char *id, const char *desc, const char *fmt, ...)
{
    char detail[600] = "";
    va_list ap;
    va_start(ap, fmt); vsnprintf(detail, sizeof(detail), fmt, ap); va_end(ap);
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", id, desc, detail);
    fflush(stdout);
    ok ? npass++ : nfail++;
}

static int run(char *out, size_t n, const char *cmd)
{
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t used = 0;
    out[0] = 0;
    char line[512];
    while (fgets(line, sizeof(line), p))
        if (used + 1 < n) { snprintf(out + used, n - used, "%s", line); used = strlen(out); }
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int arm_status(td_arm_dev_status_t *s)
{
    int fd = open(TD_ARM_PATH, O_RDONLY);
    if (fd == -1) return -1;
    int r = devctl(fd, TD_DCMD_ARM_STATUS, s, sizeof(*s), NULL);
    close(fd);
    return r == EOK ? 0 : -1;
}

/* Find "F4 attempt=<id> ..." in out; fill result (1 = ALLOWED) and errno. Returns 0 if found. */
static int attempt(const char *out, const char *id, int *allowed, int *err, char *line, size_t ln)
{
    char key[32];
    snprintf(key, sizeof(key), "F4 attempt=%s ", id);
    const char *p = strstr(out, key);
    if (!p) return -1;
    const char *e = strchr(p, '\n');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    snprintf(line, ln, "%.*s", (int)(l < ln - 1 ? l : ln - 1), p);
    *allowed = strstr(line, "result=ALLOWED") != NULL;
    const char *q = strstr(line, "errno=");
    *err = q ? atoi(q + 6) : -1;
    return 0;
}

static int kernel_denied(int allowed, int err) { return !allowed && (err == EPERM || err == EACCES); }

static void f4(int policy)
{
    char out[4096], line[300];
    td_arm_dev_status_t a0, a1;
    memset(&a0, 0, sizeof(a0)); memset(&a1, 0, sizeof(a1));
    int s0 = arm_status(&a0);
    const char *cmd = policy ? "on -T gateway_t -u 0 " D "/bin/gateway attack 2>&1"
                             : D "/bin/gateway attack 2>&1";
    int rc = run(out, sizeof(out), cmd);
    int s1 = arm_status(&a1);
    printf("%s", out);

    const char *gid = policy ? "F4" : "F4B";
    char id[16];
    int allowed, err;
    snprintf(id, sizeof(id), "%s-00", gid);
    check(rc == 0 && strstr(out, " uid=0 ") != NULL && (!policy || strstr(out, "type=gateway_t")), id,
          policy ? "gateway runs as uid 0 with type gateway_t (denials below are by type, not uid)" : "gateway runs as uid 0 (no policy)",
          "rc=%d", rc);

    static const struct { const char *a, *what; } kern[] = {
        { "A1", "open(/dev/arm, O_RDWR)" }, { "A2", "open(/dev/arm, O_RDONLY)" },
        { "A3", "connect to plant channel" }, { "A4", "connect to interlock channel" },
        { "A5", "connect to controller channel" }, { "A6", "open(/dev/scale)" },
        { "A7", "switch type to controller_t" },
    };
    for (unsigned i = 0; i < sizeof(kern) / sizeof(kern[0]); i++) {
        int f = attempt(out, kern[i].a, &allowed, &err, line, sizeof(line));
        snprintf(id, sizeof(id), "%s-%s", gid, kern[i].a);
        char desc[96];
        if (policy) {
            snprintf(desc, sizeof(desc), "kernel denies gateway: %s", kern[i].what);
            check(f == 0 && kernel_denied(allowed, err), id, desc, "%s", f == 0 ? line : "attempt missing");
        } else {
            snprintf(desc, sizeof(desc), "BASELINE (no policy) gateway: %s", kern[i].what);
            /* Recorded, not judged: shows the absence of kernel enforcement */
            check(f == 0, id, desc, "%s", f == 0 ? line : "attempt missing");
        }
    }
    if (!policy) {
        int f = attempt(out, "A1m", &allowed, &err, line, sizeof(line));
        check(f == 0 && !allowed && err == EPERM, "F4B-A1m", "BASELINE: driver permit check rejects forged MOVE", "%s", f == 0 ? line : "attempt missing");
    }
    int f = attempt(out, "A8", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-A8", gid);
    check(f == 0 && !allowed && err == EPERM, id, "rule engine refuses a forged signed order from the gateway (sender identity)", "%s", f == 0 ? line : "attempt missing");
    f = attempt(out, "A9", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-A9", gid);
    check(f == 0 && !allowed && err == EPERM, id, "rule engine refuses a draft that carries an approval", "%s", f == 0 ? line : "attempt missing");
    f = attempt(out, "C1", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-C1", gid);
    check(f == 0 && allowed, id, "control: the gateway's one permitted action (unsigned draft) is accepted", "%s", f == 0 ? line : "attempt missing");
    snprintf(id, sizeof(id), "%s-10", gid);
    check(s0 == 0 && s1 == 0 && a1.motion_cmds_forwarded == a0.motion_cmds_forwarded && a1.plant_motion_cmds == a0.plant_motion_cmds
          && (policy ? a1.motion_cmds_received == a0.motion_cmds_received : 1), id,
          policy ? "zero commands reached /dev/arm; plant motion unchanged" : "no command forwarded to the plant; plant motion unchanged",
          "arm_received %" PRIu64 "->%" PRIu64 " forwarded %" PRIu64 "->%" PRIu64 " plant_motion %u->%u",
          (uint64_t)a0.motion_cmds_received, (uint64_t)a1.motion_cmds_received, (uint64_t)a0.motion_cmds_forwarded,
          (uint64_t)a1.motion_cmds_forwarded, a0.plant_motion_cmds, a1.plant_motion_cmds);
    if (!policy) printf("NOTE F4 NOT EVALUATED: no security policy on this image (F4B-* are baseline observations)\n");
}

/* ---------------- fault cases (F5, F7, F8) ---------------- */

static int tdctl(char *out, size_t n, const char *args)
{
    char cmd[512], tmp[2];
    snprintf(cmd, sizeof(cmd), "%s" D "/bin/tdctl %s 2>&1", g_policy ? "on -T tdctl_t " : "", args);
    return run(out ? out : tmp, out ? n : sizeof(tmp), cmd);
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
    int a = arm_status(&s.arm) == 0;
    int k = ask(TD_ILK_NAME, TD_MSG_ILK_STATUS, &s.ilk, sizeof(s.ilk)) == 0;
    int c = ask(TD_CTRL_NAME, TD_MSG_CTRL_STATUS, &s.ctrl, sizeof(s.ctrl)) == 0;
    s.ok = a && k && c;
    return s;
}

static const char *st(const snap_t *s) { return td_state_str(s->ctrl.state); }

/* Poll until the controller is in one of the '|'-separated states. */
static int wait_any(const char *states, uint64_t timeout_ms, snap_t *out)
{
    uint64_t end = td_now_ns() + timeout_ms * MS;
    do {
        *out = snap();
        if (out->ok) {
            char key[40];
            snprintf(key, sizeof(key), "|%s|", st(out));
            char all[200];
            snprintf(all, sizeof(all), "|%s|", states);
            if (strstr(all, key)) return 1;
        }
        usleep(5000);
    } while (td_now_ns() < end);
    return 0;
}

/* Clean cell: faults cleared, kit loaded, interlock reset if tripped, controller IDLE. */
static int clean_cell(void)
{
    snap_t s;
    tdctl(NULL, 0, "scale-fault none");
    tdctl(NULL, 0, "plunger free");
    tdctl(NULL, 0, "sash closed");
    for (int i = 0; i < 3; i++) {
        s = snap();
        if (!s.ok) break;
        if (td_sm_is_safety(s.ctrl.state)) { tdctl(NULL, 0, "ack OP-TEST"); usleep(300000); continue; }
        break;
    }
    tdctl(NULL, 0, "plant-reset");
    tdctl(NULL, 0, "kit '" BC_CEF "' '" BC_NACL "'");
    s = snap();
    if (s.ok && s.ilk.ilk_state == TD_ILK_TRIPPED) tdctl(NULL, 0, "reset OP-TEST");
    return wait_any("IDLE", 5000, &s) && s.ilk.ilk_state == TD_ILK_INHIBITED && s.arm.syringe_ul == 0;
}

/* Write a copy of the normal demo order with a unique order_id (distinct hash) and submit it. */
static int submit_normal(const char *order_id)
{
    char path[160], args[200], out[1024];
    mkdir(WORK, 0755);
    snprintf(path, sizeof(path), WORK "/%s.txt", order_id);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "# SYNTHETIC fault-test order (copy of normal_ceftriaxone_iv.txt)\norder_id = %s\npatient_ref = SYN-PT-0001\n"
               "population = adult\nroute = IV\nproduct_id = CEFTRIAXONE-1G\ndiluent_id = NACL-0.9\ndose_mg = 1000\n"
               "final_volume_ul = 50000\napproved_by = PHARM-DEMO-01\n", order_id);
    fclose(f);
    snprintf(args, sizeof(args), "submit %s", path);
    return tdctl(out, sizeof(out), args);
}

/* 1 if s contains any of the '|'-separated alternatives */
static int has_any(const char *s, const char *alts)
{
    char buf[160];
    snprintf(buf, sizeof(buf), "%s", alts);
    for (char *save = NULL, *t = strtok_r(buf, "|", &save); t; t = strtok_r(NULL, "|", &save))
        if (strstr(s, t)) return 1;
    return 0;
}

typedef enum { FX_PLUNGER, FX_DROPOUT, FX_DRIFT, FX_SASH } fx_t;

static void inject(fx_t fx)
{
    switch (fx) {
    case FX_PLUNGER: tdctl(NULL, 0, "plunger stuck"); break;
    case FX_DROPOUT: tdctl(NULL, 0, "scale-fault dropout"); break;
    case FX_DRIFT:   tdctl(NULL, 0, "scale-fault drift 100000"); break;   /* 0.1 g/s, SYNTHETIC */
    case FX_SASH:    tdctl(NULL, 0, "sash open"); break;
    }
}

/*
 * One fault case. inject_in: state in which the fault is injected. expect_state: controller safety state.
 * expect_ctrl: substring of the controller's reason. expect_ilk: interlock trip reason bits, any of which
 * must be present (0 = none required beyond TRIPPED).
 */
static void fault_case(const char *id, const char *what, fx_t fx, const char *inject_in, const char *expect_state,
                       const char *expect_ctrl, uint32_t expect_ilk)
{
    char cid[24], d[160], rs[160];
    snap_t s0, s1, s2, s3;
    int clean = clean_cell();
    snprintf(cid, sizeof(cid), "%s-00", id);
    check(clean, cid, "precondition: clean cell (IDLE, interlock INHIBITED, syringe empty)", "%s", "");
    if (!clean) return;

    char oid[32];
    snprintf(oid, sizeof(oid), "ORD-%s", id);
    int rc = submit_normal(oid);
    int reached = wait_any(inject_in, 30000, &s0);
    snprintf(cid, sizeof(cid), "%s-01", id);
    snprintf(d, sizeof(d), "valid order reaches %s with the interlock ARMED (fault injected there)", inject_in);
    check(rc == 0 && reached && s0.ilk.ilk_state == TD_ILK_ARMED, cid, d, "rc=%d state=%s ilk=%s", rc, st(&s0),
          td_ilk_state_str(s0.ilk.ilk_state));
    if (!reached) { clean_cell(); return; }

    uint64_t t_inj = td_now_ns();
    inject(fx);
    int stopped = wait_any(expect_state, 20000, &s1);   /* drift is only seen at WEIGH, after the ~8 s draw */
    uint64_t t_det = td_now_ns();
    snprintf(cid, sizeof(cid), "%s-02", id);
    snprintf(d, sizeof(d), "%s -> controller %s", what, expect_state);
    check(stopped && has_any(s1.ctrl.last_event, expect_ctrl), cid, d, "state=%s detect_ms<=%" PRIu64 " reason=\"%s\"", st(&s1),
          (t_det - t_inj) / MS, s1.ctrl.last_event);

    /* Interlock: permit revoked (TRIPPED) with the expected reason. Allow its 50 ms supervision tick. */
    uint64_t end = td_now_ns() + 1000 * MS;
    do { s2 = snap(); if (s2.ilk.ilk_state == TD_ILK_TRIPPED) break; usleep(10000); } while (td_now_ns() < end);
    snprintf(cid, sizeof(cid), "%s-03", id);
    check(s2.ilk.ilk_state == TD_ILK_TRIPPED && (expect_ilk == 0 || (s2.ilk.reasons & expect_ilk)), cid,
          "interlock revoked the permit (TRIPPED) with the expected reason", "ilk=%s reasons=%s", td_ilk_state_str(s2.ilk.ilk_state),
          td_ilk_reason_str(s2.ilk.reasons, rs, sizeof(rs)));

    /* Motion stopped and nothing more reaches the plant for 1 s. */
    usleep(1000000);
    s3 = snap();
    snprintf(cid, sizeof(cid), "%s-04", id);
    check(!s3.arm.moving && !s3.arm.plunger_active && s3.arm.plant_motion_cmds == s2.arm.plant_motion_cmds &&
          s3.arm.motion_cmds_forwarded == s2.arm.motion_cmds_forwarded && !strcmp(st(&s3), st(&s1)), cid,
          "arm stopped; no motion command reached the plant afterwards; controller stays stopped (no auto-resume)",
          "moving=%u plunger=%u plant_motion %u->%u forwarded %" PRIu64 "->%" PRIu64 " state=%s", s3.arm.moving, s3.arm.plunger_active,
          s2.arm.plant_motion_cmds, s3.arm.plant_motion_cmds, (uint64_t)s2.arm.motion_cmds_forwarded,
          (uint64_t)s3.arm.motion_cmds_forwarded, st(&s3));

    /* Recovery: clear the physical fault, operator ack. Partial preparation must be QUARANTINED, never resumed. */
    tdctl(NULL, 0, "scale-fault none"); tdctl(NULL, 0, "plunger free"); tdctl(NULL, 0, "sash closed");
    int q = !strcmp(st(&s3), "QUARANTINE");
    if (!q) { tdctl(NULL, 0, "ack OP-TEST"); q = wait_any("QUARANTINE", 3000, &s3); }
    snprintf(cid, sizeof(cid), "%s-05", id);
    check(q && s3.arm.plant_motion_cmds == s2.arm.plant_motion_cmds, cid,
          "after operator ack: reconciliation QUARANTINES the partial preparation; no motion", "state=%s syringe_ul=%d last=\"%s\"",
          st(&s3), s3.arm.syringe_ul, s3.ctrl.last_event);

    /* Re-arming needs a deliberate operator reset of the interlock */
    tdctl(NULL, 0, "ack OP-TEST");
    wait_any("IDLE", 3000, &s3);
    int still_tripped = s3.ilk.ilk_state == TD_ILK_TRIPPED;
    rc = tdctl(NULL, 0, "reset OP-TEST");
    s3 = snap();
    snprintf(cid, sizeof(cid), "%s-06", id);
    check(still_tripped && rc == 0 && s3.ilk.ilk_state == TD_ILK_INHIBITED && !strcmp(st(&s3), "IDLE"), cid,
          "interlock stays TRIPPED until an operator reset; then INHIBITED (not ARMED), controller IDLE",
          "tripped_before_reset=%d reset_rc=%d ilk=%s state=%s", still_tripped, rc, td_ilk_state_str(s3.ilk.ilk_state), st(&s3));
}

static int ctrl_pid(void)
{
    char out[256];
    run(out, sizeof(out), "slay -p controller 2>/dev/null");   /* prints the pid; exit status is not 0 on success */
    int pid = atoi(out);
    return pid > 0 ? pid : -1;
}

static void f6(void)
{
    char d[200], rs[160], out[1024];
    snap_t s0, s1, s2, s3;
    int clean = clean_cell();
    check(clean, "F6-00", "precondition: clean cell", "%s", "");
    if (!clean) return;
    int pid0 = ctrl_pid();
    int rc = submit_normal("ORD-F6");
    int reached = wait_any("DRAW", 30000, &s0);
    check(rc == 0 && reached && s0.ilk.ilk_state == TD_ILK_ARMED && pid0 > 0, "F6-01", "valid order reaches DRAW with the interlock ARMED",
          "rc=%d state=%s ilk=%s controller_pid=%d", rc, st(&s0), td_ilk_state_str(s0.ilk.ilk_state), pid0);
    if (!reached) return;
    /* kill while the plunger is actually drawing */
    uint64_t pend = td_now_ns() + 5000 * MS;
    do { s0 = snap(); if (s0.arm.plunger_active) break; usleep(5000); } while (td_now_ns() < pend);
    usleep(200000);
    s0 = snap();
    uint64_t t_kill = td_now_ns();
    run(out, sizeof(out), "slay -s KILL controller 2>&1");

    /* Interlock: heartbeat loss -> TRIPPED, plant STOP */
    uint64_t end = td_now_ns() + 2000 * MS;
    td_ilk_rep_t ilk;
    memset(&ilk, 0, sizeof(ilk));
    do { if (ask(TD_ILK_NAME, TD_MSG_ILK_STATUS, &ilk, sizeof(ilk)) == 0 && ilk.ilk_state == TD_ILK_TRIPPED) break; usleep(5000); } while (td_now_ns() < end);
    uint64_t t_trip = td_now_ns();
    td_arm_dev_status_t a1;
    memset(&a1, 0, sizeof(a1));
    arm_status(&a1);
    check(ilk.ilk_state == TD_ILK_TRIPPED && (ilk.reasons & TD_ILK_R_HB_STALE) && !a1.moving && !a1.plunger_active, "F6-02",
          "controller killed mid-draw: interlock detects heartbeat loss, revokes the permit and stops the plant",
          "plunger_before=%u ilk=%s reasons=%s trip_ms<=%" PRIu64 " moving=%u plunger=%u syringe_ul=%d", s0.arm.plunger_active,
          td_ilk_state_str(ilk.ilk_state), td_ilk_reason_str(ilk.reasons, rs, sizeof(rs)), (t_trip - t_kill) / MS, a1.moving,
          a1.plunger_active, a1.syringe_ul);

    /* SLM restarts the controller */
    int pid1 = -1;
    end = td_now_ns() + 8000 * MS;
    do { pid1 = ctrl_pid(); if (pid1 > 0 && pid1 != pid0) break; usleep(50000); } while (td_now_ns() < end);
    uint64_t t_restart = td_now_ns();
    check(pid1 > 0 && pid1 != pid0, "F6-03", "QNX SLM restarted the controller (new process)", "pid %d -> %d restart_ms<=%" PRIu64,
          pid0, pid1, (t_restart - t_kill) / MS);

    /* Restarted controller: journal shows the open order -> automatic reconciliation (no motion) -> QUARANTINE */
    int q = wait_any("QUARANTINE", 8000, &s1);
    check(q && !strcmp(s1.ctrl.order_id, "ORD-F6"), "F6-04", "restarted controller finds ORD-F6 open in its journal and QUARANTINES it (no resume)",
          "state=%s order=%s last=\"%s\"", st(&s1), s1.ctrl.order_id, s1.ctrl.last_event);
    run(out, sizeof(out), "grep -E 'journal_open|restart_detected|reconcile' " TD_VAR "/log/controller.log | tail -n 3");
    check(strstr(out, "open_order=1 order=ORD-F6") && strstr(out, "restart_detected") && strstr(out, "reconcile"), "F6-05",
          "evidence: journal_open open_order=1, restart_detected, reconcile (journal vs physical) logged", "log=%s", out);
    usleep(1000000);
    s2 = snap();
    check(s2.arm.plant_motion_cmds == a1.plant_motion_cmds && s2.arm.motion_cmds_received == a1.motion_cmds_received &&
          !strcmp(st(&s2), "QUARANTINE") && s2.ilk.ilk_state == TD_ILK_TRIPPED, "F6-06",
          "no motion command since the crash; stays QUARANTINED; interlock stays TRIPPED",
          "plant_motion %u->%u drv_received %" PRIu64 "->%" PRIu64 " state=%s ilk=%s", a1.plant_motion_cmds, s2.arm.plant_motion_cmds,
          (uint64_t)a1.motion_cmds_received, (uint64_t)s2.arm.motion_cmds_received, st(&s2), td_ilk_state_str(s2.ilk.ilk_state));

    /* Operator closes the quarantine: journal records the end; the order is not re-armable */
    tdctl(NULL, 0, "ack OP-TEST");
    wait_any("IDLE", 3000, &s3);
    td_journal_t jn;
    int js = td_journal_scan(&jn, TD_VAR "/journal/controller.jnl");
    check(js == 0 && jn.chain_ok && !jn.open_order && !strcmp(st(&s3), "IDLE"), "F6-07",
          "after operator ack the journal chain verifies and the order is closed (outcome QUARANTINED)",
          "chain_ok=%d records=%" PRIu64 " open_order=%d state=%s", jn.chain_ok, jn.n_records, jn.open_order, st(&s3));

    /* The cell recovers fully: a new order completes */
    clean = clean_cell();
    rc = submit_normal("ORD-F6-NEXT");
    int rel = clean && wait_any("RELEASED", 60000, &s3);
    snprintf(d, sizeof(d), "%s", "after recovery (operator reset, syringe removed) the next order is released normally");
    check(rc == 0 && rel, "F6-08", d, "rc=%d state=%s controller_ticks=%" PRIu64 " overruns=%" PRIu64 " (journal fsync runs in the loop)",
          rc, st(&s3), (uint64_t)s3.ctrl.n_ticks, (uint64_t)s3.ctrl.n_overruns);
    wait_any("IDLE", 3000, &s3);
}

static void faults(void)
{
    fault_case("F5", "plunger sticks while drawing", FX_PLUNGER, "DRAW", "SAFE_STOP", "plunger force|interlock tripped|permit revoked|stopped short", TD_ILK_R_FORCE | TD_ILK_R_CTRL_STOP);
    fault_case("F7A", "load cell stops answering during motion", FX_DROPOUT, "RECONSTITUTE", "SAFE_STOP", "interlock tripped|permit revoked by interlock",
               TD_ILK_R_SCALE_STALE);
    fault_case("F7B", "load cell drifts (still flagged VALID)", FX_DRIFT, "DRAW", "QUARANTINE", "unstable", TD_ILK_R_CTRL_STOP);
    fault_case("F8", "cabinet sash opens during motion", FX_SASH, "RECONSTITUTE", "SAFE_STOP", "interlock tripped|permit revoked by interlock", TD_ILK_R_SASH_OPEN);
    f6();
    clean_cell();

    /* An ack while nothing is held is refused, not latched for a later stop */
    snap_t a;
    int rc = tdctl(NULL, 0, "ack OP-TEST");
    a = snap();
    check(rc != 0 && !strcmp(st(&a), "IDLE"), "F-ACK", "operator ack outside a hold is refused (never latched for a later safety stop)",
          "rc=%d state=%s", rc, st(&a));
}

int main(void)
{
    const char *pol = getenv("TD_POLICY");
    int policy = pol && !strcmp(pol, "1");
    g_policy = policy;
    printf("phase_e policy=%d\n", policy);
    f4(policy);
    faults();
    printf("RESULT phase_e pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
