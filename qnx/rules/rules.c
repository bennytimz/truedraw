/*
 * TrueDraw rule-engine process. Loads the drug library, evaluates submitted orders with the
 * deterministic engine (core/td_rules.c), tells the INTERLOCK directly about every PASS (so
 * the controller is never the messenger for approval), and queues evaluated orders for the
 * controller. Each message is accepted only from its intended sender (td_sender_is: the kernel-
 * attested security type when a policy is loaded):
 *   SUBMIT_ORDER (signed order)  - operator tool only (tdctl)
 *   SUBMIT_DRAFT (unsigned draft) - AI gateway only; stored as AWAITING_PHARMACIST, never
 *                                  evaluated, queued or sent to the interlock
 *   CHECK_ORDER (evaluate only)  - operator tool only (tdctl); verdict + findings, NEVER queued, interlock never
 *                                  told (used to show what the rules say about a draft without anything moving)
 *   NEXT_ORDER                   - controller only
 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_server.h"
#include "td_druglib.h"
#include "td_rules.h"

#define QLEN 8

typedef union {
    uint16_t              type;
    struct _pulse         pulse;
    td_hdr_t              hdr;
    td_submit_order_req_t submit;
    td_submit_draft_req_t draft;
    uint8_t               raw[1024];
} rx_buf_t;

typedef struct { td_order_t order; td_rule_result_t res; } entry_t;

static td_druglib_t LIB;
static entry_t Q[QLEN];
static int qhead, qcount;
static int ilk = -1;
#define NDRAFTS 8
static td_order_t DRAFTS[NDRAFTS];
static uint32_t n_drafts;
static uint32_t seq;

static int notify_interlock_once(const td_order_t *o, const td_rule_result_t *r)
{
    if (ilk == -1) ilk = name_open(TD_ILK_NAME, 0);
    if (ilk == -1) return -1;
    td_rule_result_req_t req;
    td_ack_rep_t rep;
    memset(&req, 0, sizeof(req));
    td_hdr_init(&req.hdr, TD_MSG_RULE_RESULT, sizeof(req), ++seq);
    req.order = *o;
    req.order_hash = r->order_hash;
    req.verdict = r->verdict;
    if (td_send(ilk, &req, sizeof(req), &rep, sizeof(rep), 100ull * 1000000ull) == -1) {
        int e = errno;
        if (e == ESRCH || e == EBADF) { name_close(ilk); ilk = -1; }
        errno = e;
        return -1;
    }
    return rep.status == EOK ? 0 : -1;
}

/* The interlock may have been restarted by SLM since the last order: a stale connection fails with ESRCH/EBADF and is
 * dropped; reconnect once to the new instance. (Still fails closed: no PASS reaches the interlock => no arming.) */
static int notify_interlock(const td_order_t *o, const td_rule_result_t *r)
{
    int was = ilk;
    int rc = notify_interlock_once(o, r);
    if (rc == -1 && was != -1 && ilk == -1) rc = notify_interlock_once(o, r);
    return rc;
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = malloc(65536);
    size_t n = buf ? fread(buf, 1, 65535, f) : 0;
    fclose(f);
    if (buf) buf[n] = 0;
    return buf;
}

/* Diagnostics: log any request this single-threaded server took more than 2 ms to handle (receive to end of handling).
 * A slow reply here delays every client queued behind it, including the controller's 20 ms loop. */
static void slow_handler(const char *what, uint64_t t0)
{
    uint64_t d = td_now_ns() - t0;
    if (d > 2000000ull) td_log("rules", "slow_handler", "msg=%s ms=%.2f", what, d / 1e6);
}
static void slow_handler_msg(uint16_t type, uint64_t t0)
{
    char t[16];
    snprintf(t, sizeof(t), "0x%x", type);
    slow_handler(t, t0);
}

int main(int argc, char **argv)
{
    const char *libpath = TD_HOME "/etc/druglib.txt";
    int c;
    while ((c = getopt(argc, argv, "l:")) != -1) {
        if (c == 'l') libpath = optarg;
        else { fprintf(stderr, "usage: %s [-l druglib]\n", argv[0]); return EXIT_FAILURE; }
    }
    char *text = slurp(libpath);
    char err[200];
    if (!text || td_druglib_parse(text, &LIB, err, sizeof(err)) != 0) {
        td_log("rules", "library_error", "path=%s error=\"%s\"", libpath, text ? err : "cannot read");
        return EXIT_FAILURE;
    }
    free(text);
    name_attach_t *att = name_attach(NULL, TD_RULES_NAME, 0);
    if (!att) { perror("rules: name_attach"); return EXIT_FAILURE; }
    td_log_async();      /* never block a request (and so the 20 ms controller loop) on a log-file write */
    td_identity_init("rules");
    td_log("rules", "start", "library=%s version=%s products=%d sources=%d", libpath, LIB.version, LIB.n_products, LIB.n_sources);

    for (;;) {
        rx_buf_t msg;
        struct _msg_info info;
        struct _pulse pulse;
        size_t len;
        rcvid_t rcvid = td_server_receive(att->chid, &msg, sizeof(msg), &info, &pulse, &len, "rules");
        if (rcvid == -1) { perror("rules: MsgReceive"); break; }
        if (rcvid == 0) continue;
        uint64_t now = td_now_ns();
        uint16_t mtype = msg.hdr.type;

        switch (msg.hdr.type) {
        case TD_MSG_SUBMIT_ORDER: {
            if (!td_sender_is(&info, "tdctl")) { char who[160]; MsgError(rcvid, EPERM); td_log("rules", "identity_reject", "msg=submit_order pid=%d sender=\"%s\" allowed=\"tdctl\"", info.pid, td_sender_desc(&info, who, sizeof(who))); break; }
            td_order_t o = msg.submit.order;
            /* force NUL termination of every string field received over IPC */
            o.order_id[TD_ID_LEN - 1] = o.patient_ref[TD_ID_LEN - 1] = o.product_id[TD_ID_LEN - 1] = 0;
            o.diluent_id[TD_ID_LEN - 1] = o.approved_by[TD_ID_LEN - 1] = 0;
            td_submit_order_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            td_rules_eval(&LIB, &o, &rep.result);
            int notified = 0;
            if (rep.result.verdict == TD_VERDICT_PASS) notified = notify_interlock(&o, &rep.result) == 0;
            if (qcount < QLEN) {
                Q[(qhead + qcount) % QLEN] = (entry_t){ .order = o, .res = rep.result };
                qcount++;
            } else {
                rep.status = EAGAIN;
            }
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            td_log("rules", "evaluated", "order=%s order_hash=0x%016" PRIx64 " verdict=%s findings=%u interlock_notified=%d queued=%d submitter_pid=%d",
                   o.order_id, rep.result.order_hash, rep.result.verdict == TD_VERDICT_PASS ? "PASS" : "FAIL",
                   rep.result.n_findings, notified, rep.status == EOK, info.pid);
            for (unsigned i = 0; i < rep.result.n_findings; i++)
                td_log("rules", "finding", "order=%s rule=%s ref=%s msg=\"%s\"", o.order_id, rep.result.findings[i].rule_id,
                       rep.result.findings[i].ref, rep.result.findings[i].msg);
            break;
        }
        case TD_MSG_CHECK_ORDER: {
            if (!td_sender_is(&info, "tdctl")) { char who[160]; MsgError(rcvid, EPERM); td_log("rules", "identity_reject", "msg=check_order pid=%d sender=\"%s\" allowed=\"tdctl\"", info.pid, td_sender_desc(&info, who, sizeof(who))); break; }
            td_order_t o = msg.submit.order;
            o.order_id[TD_ID_LEN - 1] = o.patient_ref[TD_ID_LEN - 1] = o.product_id[TD_ID_LEN - 1] = 0;
            o.diluent_id[TD_ID_LEN - 1] = o.approved_by[TD_ID_LEN - 1] = 0;
            td_submit_order_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            td_rules_eval(&LIB, &o, &rep.result);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            td_log("rules", "checked", "order=%s order_hash=0x%016" PRIx64 " verdict=%s findings=%u queued=0 interlock_notified=0",
                   o.order_id, rep.result.order_hash, rep.result.verdict == TD_VERDICT_PASS ? "PASS" : "FAIL", rep.result.n_findings);
            break;
        }
        case TD_MSG_SUBMIT_DRAFT: {
            char who[160];
            if (!td_sender_is(&info, "gateway")) { MsgError(rcvid, EPERM); td_log("rules", "identity_reject", "msg=submit_draft pid=%d sender=\"%s\" allowed=\"gateway\"", info.pid, td_sender_desc(&info, who, sizeof(who))); break; }
            td_order_t d = msg.draft.draft;
            d.order_id[TD_ID_LEN - 1] = d.patient_ref[TD_ID_LEN - 1] = d.product_id[TD_ID_LEN - 1] = 0;
            d.diluent_id[TD_ID_LEN - 1] = d.approved_by[TD_ID_LEN - 1] = 0;
            td_submit_draft_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            if (d.approved_by[0]) {
                rep.status = EPERM;
                td_log("rules", "draft_rejected", "draft_order=%s reason=\"a draft cannot carry a pharmacist approval\" approved_by_claimed=%s sender=\"%s\"",
                       d.order_id, d.approved_by, td_sender_desc(&info, who, sizeof(who)));
            } else {
                DRAFTS[n_drafts % NDRAFTS] = d;
                rep.draft_no = ++n_drafts;
                td_log("rules", "draft_received", "draft_no=%u draft_order=%s product=%s route=%s diluent=%s dose_mg=%d status=AWAITING_PHARMACIST evaluated=0 queued=0 sender=\"%s\"",
                       rep.draft_no, d.order_id, d.product_id, td_route_str(d.route), d.diluent_id, d.dose_mg, td_sender_desc(&info, who, sizeof(who)));
            }
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        case TD_MSG_NEXT_ORDER: {
            if (!td_sender_is(&info, "controller")) { char who[160]; MsgError(rcvid, EPERM); td_log("rules", "identity_reject", "msg=next_order pid=%d sender=\"%s\"", info.pid, td_sender_desc(&info, who, sizeof(who))); break; }
            td_next_order_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            if (qcount > 0) {
                entry_t *e = &Q[qhead];
                rep.has_order = 1;
                rep.order = e->order;
                rep.result = e->res;
                const td_product_t *p = td_druglib_product(&LIB, e->order.product_id);
                if (p) rep.vial_strength_mg = p->strength_mg.value;
                snprintf(rep.library_version, sizeof(rep.library_version), "%s", LIB.version);
                if (p && e->order.route <= TD_ROUTE_IM && p->route[e->order.route].recon_volume_ul.set)
                    rep.recon_volume_ul = p->route[e->order.route].recon_volume_ul.value;
                qhead = (qhead + 1) % QLEN;
                qcount--;
            }
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        default:
            MsgError(rcvid, ENOSYS);
        }
        slow_handler_msg(mtype, now);
    }
    return EXIT_FAILURE;
}
