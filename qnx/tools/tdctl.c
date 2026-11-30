/*
 * tdctl: operator / test tool for the TrueDraw cell (runs on the QNX target).
 *   tdctl submit <order.txt>            submit an order to the rule engine (prints verdict + findings)
 *   tdctl check <order.txt>             EVALUATE ONLY: the rule engine's verdict + findings; never queued, never armed
 *   tdctl kit <drug_barcode> <diluent_barcode> [spare_barcode]   load a (simulated) kit; spare = stocked look-alike vial in the rack
 *   tdctl sash open|closed              simulated cabinet sash
 *   tdctl plunger stuck|free            simulated plunger fault
 *   tdctl scale-fault none|dropout|drift [ug_per_s]   simulated load-cell fault
 *   tdctl journal                       verify the controller journal chain; report an open order
 *   tdctl pan-load <ug>                 simulated foreign mass on the scale pan (0 = none)
 *   tdctl plant-reset                   reset the simulated world (keeps the kit)
 *   tdctl status                        controller + interlock + /dev/arm status
 *   tdctl wait <STATE> [timeout_ms]     wait until the controller reaches STATE (exit 0) or time out (exit 1)
 *   tdctl ack <operator_id>             operator acknowledges a hold/stop on the controller
 *   tdctl reset-loop-stats <operator_id> start a new loop-timing window (since-start totals are kept)
 *   tdctl reset <operator_id>           operator resets a TRIPPED interlock (logged)
 * tdctl has NO access to /dev/arm (security policy: tdctl_t lacks channel_connect:arm_resmgr_t).
 * Motion only ever goes through the controller with an interlock permit; arm state is read from the plant.
 * The interlock and controller accept 'ack'/'reset' only from this executable (identity check).
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_sm.h"
#include "td_arm_dev.h"
#include "td_journal.h"
#include "td_interlock.h"

#define MS UINT64_C(1000000)
static uint32_t seq = 1;

static int call(const char *name, void *req, size_t rl, void *rep, size_t pl)
{
    int coid = name_open(name, 0);
    if (coid == -1) { fprintf(stderr, "tdctl: %s: %s\n", name, strerror(errno)); return -1; }
    int r = td_send(coid, req, rl, rep, pl, 500 * MS);
    int e = errno;
    name_close(coid);
    if (r == -1) { fprintf(stderr, "tdctl: %s: %s\n", name, strerror(e)); errno = e; }
    return r;
}

static int plant_simple(uint16_t type, void *req, size_t rl)
{
    td_ack_rep_t rep;
    td_hdr_init((td_hdr_t *)req, type, (uint32_t)rl, seq++);
    if (call(TD_PLANT_NAME, req, rl, &rep, sizeof(rep))) return 1;
    return rep.status != EOK;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

static int ctrl_status(td_ctrl_status_rep_t *s)
{
    td_simple_req_t req;
    td_hdr_init(&req.hdr, TD_MSG_CTRL_STATUS, sizeof(req), seq++);
    return call(TD_CTRL_NAME, &req, sizeof(req), s, sizeof(*s));
}

static int cmd_status(void)
{
    td_ctrl_status_rep_t c;
    if (ctrl_status(&c) == 0)
        printf("controller state=%s transitions=%" PRIu64 " rejected=%" PRIu64 " ticks=%" PRIu64 " overruns=%" PRIu64 " order=%s last=\"%s\"\n",
               td_state_str(c.state), (uint64_t)c.n_transitions, (uint64_t)c.n_rejected_transitions, (uint64_t)c.n_ticks, (uint64_t)c.n_overruns,
               c.order_id[0] ? c.order_id : "-", c.last_event);
    td_simple_req_t req;
    td_ilk_rep_t k;
    td_hdr_init(&req.hdr, TD_MSG_ILK_STATUS, sizeof(req), seq++);
    if (call(TD_ILK_NAME, &req, sizeof(req), &k, sizeof(k)) == 0) {
        char rs[160];
        printf("interlock state=%s reasons=%s permit_seq=%u arms=%" PRIu64 " trips=%" PRIu64 " permit_ok=%" PRIu64 " permit_denied=%" PRIu64
               " identity_rejects=%" PRIu64 "\n", td_ilk_state_str(k.ilk_state), td_ilk_reason_str(k.reasons, rs, sizeof(rs)), k.permit_seq,
               (uint64_t)k.n_arms, (uint64_t)k.n_trips, (uint64_t)k.n_permit_ok, (uint64_t)k.n_permit_denied, (uint64_t)k.n_identity_rejects);
    }
    /* arm state as reported by the plant (tdctl cannot open /dev/arm) */
    td_arm_status_rep_t a;
    td_hdr_init(&req.hdr, TD_MSG_ARM_STATUS, sizeof(req), seq++);
    if (call(TD_PLANT_NAME, &req, sizeof(req), &a, sizeof(a)) == 0)
        printf("arm(plant) station=%u moving=%u plunger=%u syringe_ul=%d force_mn=%d sash_closed=%u motion_cmds=%u stop_cmds=%u\n",
               a.station, a.moving, a.plunger_active, a.syringe_ul, a.force_mn, a.sash_closed, a.motion_cmds, a.stop_cmds);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: see source header\n"); return 2; }
    const char *cmd = argv[1];

    if ((!strcmp(cmd, "submit") || !strcmp(cmd, "check")) && argc == 3) {
        int check = !strcmp(cmd, "check");
        char *text = slurp(argv[2]);
        if (!text) { perror(argv[2]); return 2; }
        td_submit_order_req_t req;
        memset(&req, 0, sizeof(req));
        const char *err = NULL;
        if (td_order_parse(text, &req.order, &err)) { fprintf(stderr, "tdctl: order parse: %s\n", err ? err : "?"); return 2; }
        td_submit_order_rep_t rep;
        td_hdr_init(&req.hdr, check ? TD_MSG_CHECK_ORDER : TD_MSG_SUBMIT_ORDER, sizeof(req), seq++);
        if (call(TD_RULES_NAME, &req, sizeof(req), &rep, sizeof(rep))) return 1;
        printf("order=%s order_hash=0x%016" PRIx64 " verdict=%s findings=%u queued=%d%s\n", req.order.order_id, rep.result.order_hash,
               rep.result.verdict == TD_VERDICT_PASS ? "PASS" : "FAIL", rep.result.n_findings, !check && rep.status == EOK, check ? " mode=check_only" : "");
        for (unsigned i = 0; i < rep.result.n_findings && i < TD_MAX_FINDINGS; i++)
            printf("finding rule=%s ref=%s msg=\"%s\"\n", rep.result.findings[i].rule_id, rep.result.findings[i].ref, rep.result.findings[i].msg);
        return rep.result.verdict == TD_VERDICT_PASS ? 0 : 3;
    }
    if (!strcmp(cmd, "kit") && (argc == 4 || argc == 5)) {       /* kit DRUG DILUENT [SPARE] */
        td_load_kit_req_t req;
        memset(&req, 0, sizeof(req));
        snprintf(req.drug, sizeof(req.drug), "%s", argv[2]);
        snprintf(req.diluent, sizeof(req.diluent), "%s", argv[3]);
        if (argc == 5) snprintf(req.spare, sizeof(req.spare), "%s", argv[4]);
        return plant_simple(TD_MSG_LOAD_KIT, &req, sizeof(req));
    }
    if (!strcmp(cmd, "sash") && argc == 3) {
        td_set_sash_req_t req = { .closed = !strcmp(argv[2], "closed") };
        return plant_simple(TD_MSG_SET_SASH, &req, sizeof(req));
    }
    if (!strcmp(cmd, "plunger") && argc == 3) {
        td_set_plunger_fault_req_t req = { .stuck = !strcmp(argv[2], "stuck") };
        return plant_simple(TD_MSG_SET_PLUNGER_FAULT, &req, sizeof(req));
    }
    if (!strcmp(cmd, "scale-fault") && argc >= 3) {
        td_set_fault_req_t req;
        memset(&req, 0, sizeof(req));
        if (!strcmp(argv[2], "none")) req.fault = TD_FAULT_NONE;
        else if (!strcmp(argv[2], "dropout")) req.fault = TD_FAULT_DROPOUT;
        else if (!strcmp(argv[2], "drift") && argc == 4) { req.fault = TD_FAULT_DRIFT; req.drift_ug_per_s = atoi(argv[3]); }
        else { fprintf(stderr, "tdctl: scale-fault none|dropout|drift <ug_per_s>\n"); return 2; }
        return plant_simple(TD_MSG_SET_FAULT, &req, sizeof(req));
    }
    if (!strcmp(cmd, "pan-load") && argc == 3) {
        td_set_load_req_t req;
        memset(&req, 0, sizeof(req));
        req.load_ug = strtoll(argv[2], NULL, 0);
        return plant_simple(TD_MSG_SET_LOAD, &req, sizeof(req));
    }
    if (!strcmp(cmd, "plant-reset")) {
        td_simple_req_t req;
        return plant_simple(TD_MSG_PLANT_RESET, &req, sizeof(req));
    }
    if (!strcmp(cmd, "status")) return cmd_status();
    if (!strcmp(cmd, "journal")) {
        td_journal_t j;
        if (td_journal_scan(&j, TD_VAR "/journal/controller.jnl") != 0) { perror("journal"); return 1; }
        printf("journal records=%" PRIu64 " chain_ok=%d bad_at=%" PRIu64 " open_order=%d order=%s last_state=%s\n", j.n_records, j.chain_ok,
               j.bad_at, j.open_order, j.open_order ? j.order_id : "-", j.open_order ? j.last_state : "-");
        return j.chain_ok ? 0 : 3;
    }
    if (!strcmp(cmd, "wait") && argc >= 3) {
        uint64_t timeout = (argc > 3 ? strtoull(argv[3], NULL, 0) : 10000) * MS;
        uint64_t end = td_now_ns() + timeout;
        td_ctrl_status_rep_t c;
        do {
            if (ctrl_status(&c) == 0 && !strcmp(td_state_str(c.state), argv[2])) { printf("reached %s\n", argv[2]); return 0; }
            usleep(20000);
        } while (td_now_ns() < end);
        printf("timeout waiting for %s (state=%s last=\"%s\")\n", argv[2], td_state_str(c.state), c.last_event);
        return 1;
    }
    if (!strcmp(cmd, "reset-loop-stats") && argc == 3) {
        td_ctrl_ack_req_t req; td_ack_rep_t rep;
        memset(&req, 0, sizeof(req));
        snprintf(req.operator_id, sizeof(req.operator_id), "%s", argv[2]);
        td_hdr_init(&req.hdr, TD_MSG_CTRL_RESET_STATS, sizeof(req), seq++);
        if (call(TD_CTRL_NAME, &req, sizeof(req), &rep, sizeof(rep))) return 1;
        printf("loop stats window reset status=%d\n", rep.status);
        return rep.status != EOK;
    }
    if ((!strcmp(cmd, "ack") || !strcmp(cmd, "reset")) && argc == 3) {
        int is_ack = !strcmp(cmd, "ack");
        if (is_ack) {
            td_ctrl_ack_req_t req; td_ack_rep_t rep;
            memset(&req, 0, sizeof(req));
            snprintf(req.operator_id, sizeof(req.operator_id), "%s", argv[2]);
            td_hdr_init(&req.hdr, TD_MSG_CTRL_ACK, sizeof(req), seq++);
            if (call(TD_CTRL_NAME, &req, sizeof(req), &rep, sizeof(rep))) return 1;
            return rep.status != EOK;
        }
        td_ilk_reset_req_t req; td_ilk_rep_t rep;
        memset(&req, 0, sizeof(req));
        snprintf(req.operator_id, sizeof(req.operator_id), "%s", argv[2]);
        td_hdr_init(&req.hdr, TD_MSG_ILK_RESET, sizeof(req), seq++);
        if (call(TD_ILK_NAME, &req, sizeof(req), &rep, sizeof(rep))) return 1;
        printf("interlock reset status=%d state=%s\n", rep.status, td_ilk_state_str(rep.ilk_state));
        return rep.status != EOK;
    }
    fprintf(stderr, "tdctl: bad command\n");
    return 2;
}
