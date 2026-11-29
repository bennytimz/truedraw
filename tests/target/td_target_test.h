/*
 * Shared helpers for on-target test programs (header-only; each test is one translation unit).
 * Runs ON the QNX target as td_test_t; the operator tool is launched as tdctl_t when a policy is active.
 */
#ifndef TD_TARGET_TEST_H
#define TD_TARGET_TEST_H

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
#include <sys/stat.h>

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

static int npass, nfail, g_policy;
static uint32_t g_seq = 20000;
static const char *g_only;     /* optional group filter from argv[1], e.g. "F3" */

__attribute__((unused)) static int want(const char *group) { return !g_only || !strcmp(g_only, group); }

static void check(int ok, const char *id, const char *desc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void check(int ok, const char *id, const char *desc, const char *fmt, ...)
{
    char detail[700] = "";
    va_list ap;
    va_start(ap, fmt); vsnprintf(detail, sizeof(detail), fmt, ap); va_end(ap);
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", id, desc, detail);
    fflush(stdout);
    ok ? npass++ : nfail++;
}

static int run(char *out, size_t n, const char *cmd)
{
    char tmp[2];
    if (!out) { out = tmp; n = sizeof(tmp); }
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

static int tdctl(char *out, size_t n, const char *args)
{
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "%s" D "/bin/tdctl %s 2>&1", g_policy ? "on -T tdctl_t " : "", args);
    return run(out, n, cmd);
}

static int arm_status(td_arm_dev_status_t *s)
{
    int fd = open(TD_ARM_PATH, O_RDONLY);
    if (fd == -1) return -1;
    int r = devctl(fd, TD_DCMD_ARM_STATUS, s, sizeof(*s), NULL);
    close(fd);
    return r == EOK ? 0 : -1;
}

typedef struct { td_arm_dev_status_t arm; td_ilk_rep_t ilk; td_ctrl_status_rep_t ctrl; int ok, ctrl_ok; } snap_t;

static int ask(const char *name, uint16_t type, void *rep, size_t rl)
{
    int coid = name_open(name, 0);
    if (coid == -1) return -1;
    td_simple_req_t req;
    td_hdr_init(&req.hdr, type, sizeof(req), g_seq++);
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
    s.ctrl_ok = c;
    return s;
}

static const char *st(const snap_t *s) { return td_state_str(s->ctrl.state); }

static int wait_any(const char *states, uint64_t timeout_ms, snap_t *out)
{
    uint64_t end = td_now_ns() + timeout_ms * MS;
    char all[200];
    snprintf(all, sizeof(all), "|%s|", states);
    do {
        *out = snap();
        if (out->ctrl_ok) {          /* the controller's state alone decides (the interlock may be the thing under test) */
            char key[40];
            snprintf(key, sizeof(key), "|%s|", st(out));
            if (strstr(all, key)) return 1;
        }
        usleep(5000);
    } while (td_now_ns() < end);
    return 0;
}

static int clean_cell(void)
{
    snap_t s;
    tdctl(NULL, 0, "scale-fault none");
    tdctl(NULL, 0, "plunger free");
    tdctl(NULL, 0, "sash closed");
    tdctl(NULL, 0, "pan-load 0");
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

/* Write a SYNTHETIC copy of the normal demo order with a unique order_id and submit it as the operator. */
static int submit_normal(const char *order_id)
{
    char path[160], args[200], out[1024];
    mkdir(WORK, 0755);
    snprintf(path, sizeof(path), WORK "/%s.txt", order_id);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "# SYNTHETIC test order (copy of normal_ceftriaxone_iv.txt)\norder_id = %s\npatient_ref = SYN-PT-0001\n"
               "population = adult\nroute = IV\nproduct_id = CEFTRIAXONE-1G\ndiluent_id = NACL-0.9\ndose_mg = 1000\n"
               "final_volume_ul = 50000\napproved_by = PHARM-DEMO-01\n", order_id);
    fclose(f);
    snprintf(args, sizeof(args), "submit %s", path);
    return tdctl(out, sizeof(out), args);
}

/* Find the last journal record whose body contains all of the given substrings. */
__attribute__((unused)) static int journal_find(const char *must1, const char *must2, char *out, size_t n)
{
    FILE *f = fopen(TD_VAR "/journal/controller.jnl", "r");
    if (!f) return -1;
    char line[TD_JOURNAL_LINE + 128];
    int found = -1;
    while (fgets(line, sizeof(line), f))
        if (strstr(line, must1) && (!must2 || strstr(line, must2))) { snprintf(out, n, "%s", line); found = 0; }
    fclose(f);
    return found;
}

__attribute__((unused)) static long kv_long(const char *body, const char *key)
{
    char k[48];
    snprintf(k, sizeof(k), " %s=", key);
    const char *p = strstr(body, k);
    return p ? strtol(p + strlen(k), NULL, 0) : -999999999L;
}

static void tt_init(int argc, char **argv)
{
    const char *pol = getenv("TD_POLICY");
    g_policy = pol && !strcmp(pol, "1");
    g_only = argc > 1 ? argv[1] : NULL;
}

#endif
