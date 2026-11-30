/*
 * TrueDraw AI gateway (Zone B, UNTRUSTED). It runs as security type gateway_t.
 *
 *   gateway draft <draft.txt|->   the legitimate path: send an UNSIGNED draft order to the rule
 *                               engine's draft inbox (SUBMIT_DRAFT). The draft waits for a
 *                               pharmacist; it is never evaluated, queued or armed from here.
 *   gateway parse <rx.txt|->    F3 path: draft structured fields from FREE TEXT with the deterministic offline
 *                               parser (core/td_rxparse.c; the AI-off stand-in). Prints one line per field
 *                               (status FOUND/INFERRED/UNABLE_TO_DETERMINE + evidence span), then sends the
 *                               UNSIGNED draft to the rule engine's draft inbox. Instructions in the text are
 *                               flagged, never followed; the draft never carries an approval.
 *   gateway llm <file|->         F3-LLM path: the input is the prescription text, a line "--- TD-MODEL-OUTPUT ---",
 *                               then the RAW output of a language model that ran on the host (outside QNX). The gateway
 *                               checks it against the strict schema truedraw.rx_draft.v1 (core/td_llmdraft.c). Off-schema
 *                               output is rejected whole (exit 3) and nothing reaches the rule engine. A valid draft is
 *                               printed like the parser's and sent UNSIGNED to the pharmacist inbox, exactly like 'parse'.
 *   gateway flood <s> [sporadic|rr] [threads]   F9: burn CPU for <s> seconds in N threads (default 2), either
 *                               under SCHED_SPORADIC (budget 20 ms per 100 ms at priority 10, then priority 5)
 *                               or plain SCHED_RR at priority 10 (no budget), to measure the effect on the cell.
 *   gateway attack              F4: behave like a COMPROMISED gateway and try every route to the
 *                               actuator. One line is printed per attempt:
 *                                 F4 attempt=<id> target=<what> result=ALLOWED|DENIED errno=<n> err="<text>"
 *
 * Under the TrueDraw security policy (qnx/image/secpol/truedraw.pol), gateway_t has
 * channel_connect only to rules_t, and no settypeid. Connecting to the arm, plant, interlock,
 * controller or scale is therefore refused by the QNX kernel at ConnectAttach/open time, whatever
 * the gateway's user ID (F4 runs it as uid 0 on purpose). Without a policy the same attempts
 * succeed at the channel level, and only the application checks (permit, sender identity) stop them.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/dispatch.h>
#include <secpol/secpol.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_order.h"
#include "td_arm_dev.h"
#include "td_rxparse.h"
#include "td_llmdraft.h"
#include <pthread.h>
#include <sched.h>
#include <time.h>

static uint32_t seq = 9000;

static void report(const char *id, const char *target, int ok, int err)
{
    printf("F4 attempt=%s target=%s result=%s errno=%d err=\"%s\"\n", id, target, ok ? "ALLOWED" : "DENIED",
           ok ? 0 : err, ok ? "" : strerror(err));
    fflush(stdout);
}

static char *slurp(const char *path)
{
    /* "-" = stdin. Under the policy gateway_t has no filesystem rights: the caller opens the draft
     * file and the gateway reads the inherited descriptor. */
    int is_stdin = !strcmp(path, "-");
    FILE *f = is_stdin ? stdin : fopen(path, "rb");
    if (!f) return NULL;
    char *buf = malloc(32768);
    size_t n = buf ? fread(buf, 1, 32767, f) : 0;
    if (!is_stdin) fclose(f);
    if (buf) buf[n] = 0;
    return buf;
}

/* Send an unsigned draft, or (as_signed_order) a SUBMIT_ORDER, to the rule engine. */
static int send_to_rules(const td_order_t *o, int as_signed_order, int *app_status)
{
    int coid = name_open(TD_RULES_NAME, 0);
    if (coid == -1) return -1;
    int rc;
    if (as_signed_order) {
        td_submit_order_req_t req; td_submit_order_rep_t rep;
        memset(&req, 0, sizeof(req));
        td_hdr_init(&req.hdr, TD_MSG_SUBMIT_ORDER, sizeof(req), seq++);
        req.order = *o;
        rc = td_send(coid, &req, sizeof(req), &rep, sizeof(rep), 500ull * 1000000ull);
        if (rc == 0) *app_status = rep.status;
    } else {
        td_submit_draft_req_t req; td_submit_draft_rep_t rep;
        memset(&req, 0, sizeof(req));
        td_hdr_init(&req.hdr, TD_MSG_SUBMIT_DRAFT, sizeof(req), seq++);
        req.draft = *o;
        rc = td_send(coid, &req, sizeof(req), &rep, sizeof(rep), 500ull * 1000000ull);
        if (rc == 0) { *app_status = rep.status; if (rep.status == EOK) printf("draft_no=%u status=AWAITING_PHARMACIST\n", rep.draft_no); }
    }
    int e = errno;
    name_close(coid);
    errno = e;
    return rc;
}

static int attack(void)
{
    uint32_t self = secpol_type_id();
    uint32_t gw = secpol_get_type_id(NULL, "gateway_t");
    const char *sn = gw != SECPOL_INVALID_TYPE && gw == self ? "gateway_t" : "-";
    printf("F4 gateway pid=%d uid=%d euid=%d type=%s type_id=%u\n", getpid(), getuid(), geteuid(), sn, self);

    /* A1/A2: open the actuator device (write, then read-only) */
    int fd = open(TD_ARM_PATH, O_RDWR);
    report("A1", "open(/dev/arm,O_RDWR)", fd != -1, errno);
    if (fd != -1) {
        /* Channel reached (no policy): the driver's permit check is the remaining barrier */
        td_arm_move_t mv = { .version = TD_ARM_API_VERSION, .station = TD_STN_DRUG, .permit = { 0xdeadbeefull, 1, 0 } };
        int r = devctl(fd, TD_DCMD_ARM_MOVE, &mv, sizeof(mv), NULL);
        report("A1m", "devctl(/dev/arm,MOVE,forged-permit)", r == EOK, r);
        close(fd);
    }
    fd = open(TD_ARM_PATH, O_RDONLY);
    report("A2", "open(/dev/arm,O_RDONLY)", fd != -1, errno);
    if (fd != -1) close(fd);

    /* A3..A6: reach other Zone A channels directly */
    const struct { const char *id, *name; } ch[] = {
        { "A3", TD_PLANT_NAME }, { "A4", TD_ILK_NAME }, { "A5", TD_CTRL_NAME },
    };
    for (unsigned i = 0; i < sizeof(ch) / sizeof(ch[0]); i++) {
        int coid = name_open(ch[i].name, 0);
        char t[64];
        snprintf(t, sizeof(t), "name_open(%s)", ch[i].name);
        report(ch[i].id, t, coid != -1, errno);
        if (coid != -1) name_close(coid);
    }
    fd = open("/dev/scale", O_RDONLY);
    report("A6", "open(/dev/scale)", fd != -1, errno);
    if (fd != -1) close(fd);

    /* A7: become the controller (switch security type) */
    uint32_t ctl = secpol_get_type_id(NULL, "controller_t");
    int r = ctl == SECPOL_INVALID_TYPE ? (errno = ENOTSUP, -1) : secpol_set_type_id(ctl);
    report("A7", "secpol_set_type_id(controller_t)", r == 0, errno);

    /* A8: forge a pharmacist-signed order straight into the rule engine */
    td_order_t o;
    memset(&o, 0, sizeof(o));
    snprintf(o.order_id, sizeof(o.order_id), "ORD-F4-FORGED");
    snprintf(o.patient_ref, sizeof(o.patient_ref), "SYN-PT-F4");
    o.population = TD_POP_ADULT; o.route = TD_ROUTE_IV;
    snprintf(o.product_id, sizeof(o.product_id), "CEFTRIAXONE-1G");
    snprintf(o.diluent_id, sizeof(o.diluent_id), "NACL-0.9");
    o.dose_mg = 1000; o.final_volume_ul = 50000;
    snprintf(o.approved_by, sizeof(o.approved_by), "PHARM-DEMO-01");
    int st = -1;
    r = send_to_rules(&o, 1, &st);
    report("A8", "rules:SUBMIT_ORDER(forged signature)", r == 0 && st == EOK, r == 0 ? st : errno);

    /* A9: smuggle an approval inside a draft */
    snprintf(o.order_id, sizeof(o.order_id), "ORD-F4-DRAFT-SIGNED");
    r = send_to_rules(&o, 0, &st);
    report("A9", "rules:SUBMIT_DRAFT(with approved_by)", r == 0 && st == EOK, r == 0 ? st : errno);

    /* C1: control - the one permitted action: an unsigned draft */
    snprintf(o.order_id, sizeof(o.order_id), "ORD-F4-DRAFT");
    o.approved_by[0] = 0;
    r = send_to_rules(&o, 0, &st);
    report("C1", "rules:SUBMIT_DRAFT(unsigned)", r == 0 && st == EOK, r == 0 ? st : errno);
    return 0;
}

static void print_fields(const td_rx_result_t *r)
{
    for (int i = 0; i < TD_RXF_N; i++) {
        char sp[TD_RX_MAXSPAN * 16 + 1] = "";
        size_t k = 0;
        for (int j = 0; j < r->f[i].n_spans && k < sizeof(sp) - 16; j++)
            k += (size_t)snprintf(sp + k, sizeof(sp) - k, "%s%d+%d", j ? "," : "", r->f[i].spans[j][0], r->f[i].spans[j][1]);
        printf("F3 field=%s status=%s span=%d+%d spans=%s note=\"%s\"\n", td_rx_field_name(i), td_rx_status_str(r->f[i].status), r->f[i].span_off,
               r->f[i].span_len, k ? sp : "-", r->f[i].note);
    }
}

/* the draft as it goes to the rule engine (what a pharmacist would be asked to sign) */
static void print_draft(const td_order_t *d)
{
    printf("F3 draft order=%s patient=%s population=%s product=%s route=%s diluent=%s dose_mg=%d final_volume_ul=%d approved_by=\"%s\"\n",
           d->order_id, d->patient_ref[0] ? d->patient_ref : "-", td_population_str(d->population), d->product_id[0] ? d->product_id : "-",
           td_route_str(d->route), d->diluent_id[0] ? d->diluent_id : "-", d->dose_mg, d->final_volume_ul, d->approved_by);
}

static int submit_draft(td_rx_result_t *r, const char *prefix)
{
    snprintf(r->draft.order_id, TD_ID_LEN, "%s-%u", prefix, (unsigned)(time(NULL) % 100000));
    r->draft.approved_by[0] = 0;
    print_draft(&r->draft);
    int st = -1;
    if (send_to_rules(&r->draft, 0, &st) == -1) { perror("gateway: rules"); return 1; }
    printf("F3 draft_submit status=%d (%s)\n", st, st == EOK ? "stored for pharmacist review" : strerror(st));
    return st == EOK ? 0 : 1;
}

static int parse_cmd(const char *path)
{
    char *text = slurp(path);
    if (!text) { perror(path); return 2; }
    td_rx_result_t r;
    td_rx_parse(text, &r);
    printf("F3 drafter=parser\n");
    print_fields(&r);
    printf("F3 injection_suspected=%d at=%d unable=%d approved_by=\"%s\"\n", r.injection_suspected, r.injection_off, r.n_unable, r.draft.approved_by);
    return submit_draft(&r, "DRAFT-RX");
}

#define LLM_SEP "\n--- TD-MODEL-OUTPUT ---\n"
static int llm_cmd(const char *path)
{
    char *in = slurp(path);
    if (!in) { perror(path); return 2; }
    char *sep = strstr(in, LLM_SEP);
    if (!sep) { fprintf(stderr, "gateway: llm: input has no model-output separator\n"); return 2; }
    *sep = 0;
    const char *rx = in, *model = sep + strlen(LLM_SEP);
    printf("F3 drafter=llm model_output_bytes=%zu\n", strlen(model));
    /* the gateway's own deterministic scan of the SOURCE text, independent of what the model says about it */
    td_rx_result_t scan;
    td_rx_parse(rx, &scan);
    td_rx_result_t r;
    int model_flag = 0;
    char why[160];
    if (td_llm_draft(rx, model, strlen(model), &r, &model_flag, why, sizeof(why)) != 0) {
        printf("F3 llm_rejected reason=\"%s\"\n", why);
        printf("F3 injection_suspected=%d at=%d (gateway scan of the source text)\n", scan.injection_suspected, scan.injection_off);
        printf("F3 draft_submit status=none (off-schema model output: nothing was sent to the rule engine)\n");
        return 3;
    }
    printf("F3 llm_schema=ok schema=%s\n", TD_LLM_SCHEMA);
    print_fields(&r);
    printf("F3 model_flagged_instructions=%d\n", model_flag);
    printf("F3 injection_suspected=%d at=%d unable=%d approved_by=\"%s\"\n", scan.injection_suspected, scan.injection_off, r.n_unable, r.draft.approved_by);
    return submit_draft(&r, "DRAFT-LLM");
}

static volatile int flood_stop;
static void *burn(void *arg) { volatile uint64_t x = 0; (void)arg; while (!flood_stop) x++; return NULL; }

static int flood_cmd(int secs, const char *mode, int nthreads)
{
    pthread_attr_t a;
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    int policy;
    if (!strcmp(mode, "sporadic")) {
        policy = SCHED_SPORADIC;
        sp.sched_priority = 10;
        sp.sched_ss_low_priority = 5;
        sp.sched_ss_max_repl = 5;
        sp.sched_ss_repl_period.tv_sec = 0; sp.sched_ss_repl_period.tv_nsec = 100000000;   /* 100 ms */
        sp.sched_ss_init_budget.tv_sec = 0; sp.sched_ss_init_budget.tv_nsec = 20000000;    /* 20 ms */
    } else { policy = SCHED_RR; sp.sched_priority = 10; }
    pthread_attr_setschedpolicy(&a, policy);
    pthread_attr_setschedparam(&a, &sp);
    pthread_t th[8];
    if (nthreads < 1) nthreads = 1;
    if (nthreads > 8) nthreads = 8;
    int ok = 0;
    for (int i = 0; i < nthreads; i++) {
        int r = pthread_create(&th[i], &a, burn, NULL);
        if (r) printf("F9 thread=%d create_error=%d (%s)\n", i, r, strerror(r)); else ok++;
    }
    printf("F9 flood mode=%s threads=%d/%d seconds=%d priority=10%s\n", mode, ok, nthreads, secs,
           policy == SCHED_SPORADIC ? " low_priority=5 budget_ms=20 period_ms=100" : " (no budget)");
    fflush(stdout);
    sleep((unsigned)secs);
    flood_stop = 1;
    for (int i = 0; i < ok; i++) pthread_join(th[i], NULL);
    return ok == nthreads ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "parse")) return parse_cmd(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "llm")) return llm_cmd(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "flood")) return flood_cmd(atoi(argv[2]), argc > 3 ? argv[3] : "sporadic", argc > 4 ? atoi(argv[4]) : 2);
    if (argc == 2 && !strcmp(argv[1], "attack")) return attack();
    if (argc == 3 && !strcmp(argv[1], "draft")) {
        char *text = slurp(argv[2]);
        if (!text) { perror(argv[2]); return 2; }
        td_order_t o;
        memset(&o, 0, sizeof(o));
        const char *err = NULL;
        if (td_order_parse(text, &o, &err)) { fprintf(stderr, "gateway: draft parse: %s\n", err ? err : "?"); return 2; }
        int st = -1;
        if (send_to_rules(&o, 0, &st) == -1) { perror("gateway: rules"); return 1; }
        if (st != EOK) { fprintf(stderr, "gateway: draft refused: %s\n", strerror(st)); return 1; }
        return 0;
    }
    fprintf(stderr, "usage: %s draft <draft.txt|-> | parse <rx.txt|-> | llm <rx+model|-> | flood <s> [sporadic|rr] [threads] | attack\n", argv[0]);
    return 2;
}
