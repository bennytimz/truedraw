/*
 * TrueDraw rule-engine process. Loads the drug library, evaluates submitted orders with the
 * deterministic engine (core/td_rules.c), tells the INTERLOCK directly about every PASS (so
 * the controller is never the messenger for approval), and queues evaluated orders for the
 * controller. Submission is unprivileged: any process may submit; nothing passes unless the
 * rules pass. Only the controller may pop the queue.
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
    uint8_t               raw[1024];
} rx_buf_t;

typedef struct { td_order_t order; td_rule_result_t res; } entry_t;

static td_druglib_t LIB;
static entry_t Q[QLEN];
static int qhead, qcount;
static int ilk = -1;
static uint32_t seq;

static int notify_interlock(const td_order_t *o, const td_rule_result_t *r)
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

int main(int argc, char **argv)
{
    const char *libpath = "/data/home/root/truedraw/etc/druglib.txt";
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
    td_log("rules", "start", "library=%s version=%s products=%d sources=%d", libpath, LIB.version, LIB.n_products, LIB.n_sources);

    for (;;) {
        rx_buf_t msg;
        struct _msg_info info;
        struct _pulse pulse;
        size_t len;
        rcvid_t rcvid = td_server_receive(att->chid, &msg, sizeof(msg), &info, &pulse, &len, "rules");
        if (rcvid == -1) { perror("rules: MsgReceive"); break; }
        if (rcvid == 0) continue;

        switch (msg.hdr.type) {
        case TD_MSG_SUBMIT_ORDER: {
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
        case TD_MSG_NEXT_ORDER: {
            if (!td_sender_is(info.pid, "controller")) { MsgError(rcvid, EPERM); td_log("rules", "identity_reject", "msg=next_order pid=%d", info.pid); break; }
            td_next_order_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            if (qcount > 0) {
                entry_t *e = &Q[qhead];
                rep.has_order = 1;
                rep.order = e->order;
                rep.result = e->res;
                const td_product_t *p = td_druglib_product(&LIB, e->order.product_id);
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
    }
    return EXIT_FAILURE;
}
