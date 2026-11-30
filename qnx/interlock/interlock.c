/*
 * TrueDraw safety interlock process.
 *
 * - Boots INHIBITED. Arms only via td_ilk_try_arm() (core/td_interlock.c) with inputs it gathers
 *   ITSELF: rule PASS (delivered by the rules process, never the controller), kit barcodes and
 *   sash (read from the plant), scale freshness (read from /dev/scale), controller heartbeat age.
 * - Supervises every TICK_MS via a timer pulse; any violation trips it and it commands the
 *   plant to STOP directly (not via the controller or the arm driver).
 * - Answers /dev/arm's PERMIT_CHECK for every motion command.
 * - Sender identity per message type is checked from /proc/<pid>/exefile (Phase D measure;
 *   Phase E replaces it with QNX security-policy types).
 * - An approved order can be armed for once: DISARM consumes the approval.
 */
#include <errno.h>
#include <sched.h>
#include <pthread.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_server.h"
#include "td_scale_dev.h"
#include "td_interlock.h"
#include "td_sm.h"
#include "td_grav.h"

#define MS 1000000ull
#define TICK_NS         (50 * MS)
#define MAX_APPROVED    8
/* Gravimetric constants: core/td_grav.h (density ASSUMED, tolerance = engineering threshold). The tare is
 * MEASURED by the interlock itself (TD_MSG_RECORD_TARE), after it has checked via its own plant read that the
 * empty syringe is on the scale. */

typedef union {
    uint16_t             type;
    struct _pulse        pulse;
    td_hdr_t             hdr;
    td_rule_result_req_t rule;
    td_order_hash_req_t  oh;
    td_heartbeat_req_t   hb;
    td_permit_req_t      permit;
    td_ilk_reset_req_t   reset;
    uint8_t              raw[1024];
} rx_buf_t;

typedef struct { int used, consumed; uint64_t hash; td_order_t order; } approved_t;

static td_ilk_t K;
/* Engineering thresholds (not clinical). The force limit is the same value the controller uses
 * (TD_PLUNGER_FORCE_LIMIT_MN), checked independently on the interlock's own plant read: whichever sees it first stops. */
static td_ilk_limits_t LIM = { .max_scale_age_ns = 500 * MS, .max_hb_age_ns = 300 * MS, .permit_ttl_ns = 500 * MS,
                               .max_force_mn = TD_PLUNGER_FORCE_LIMIT_MN };
static approved_t APPROVED[MAX_APPROVED];
static int plant_coid = -1, scale_fd = -1;
static uint32_t seq;
static uint64_t last_hb_ns;
static uint64_t st_last_ns;                /* when the plant last answered a status read */
static uint64_t n_scale_stale_tolerated;   /* supervision ticks that saw a STALE (not FAULT) scale sample within max age */
static long long plant_age_ms(void) { return st_last_ns ? (long long)((td_now_ns() - st_last_ns) / MS) : -1LL; }
static uint32_t ctrl_state;
static uint64_t n_identity_rejects;
static int32_t tolerance_ppm = TD_GRAV_TOLERANCE_PPM_DEFAULT;   /* ENGINEERING DEMO THRESHOLD, not clinical */
#define PLANT_FRESH_NS (200 * MS)   /* engineering limit: plant readings older than this are unreadable */
static int64_t tare_ug;          /* interlock's own tare read for tare_hash (0 = none) */
static uint64_t tare_hash;
static char today[8];

static approved_t *find_approved(uint64_t h)
{
    for (int i = 0; i < MAX_APPROVED; i++)
        if (APPROVED[i].used && !APPROVED[i].consumed && APPROVED[i].hash == h) return &APPROVED[i];
    return NULL;
}

static int plant(void)
{
    if (plant_coid == -1) plant_coid = name_open(TD_PLANT_NAME, 0);
    return plant_coid;
}

static int plant_status(td_arm_status_rep_t *rep)
{
    if (plant() == -1) return -1;
    td_simple_req_t req;
    td_hdr_init(&req.hdr, TD_MSG_ARM_STATUS, sizeof(req), ++seq);
    if (td_send(plant_coid, &req, sizeof(req), rep, sizeof(*rep), 30 * MS) == -1) {
        if (errno == ESRCH || errno == EBADF) { name_close(plant_coid); plant_coid = -1; }
        return -1;
    }
    return 0;
}

static int plant_kit(td_kit_rep_t *rep)
{
    if (plant() == -1) return -1;
    td_simple_req_t req;
    td_hdr_init(&req.hdr, TD_MSG_KIT_READ, sizeof(req), ++seq);
    return td_send(plant_coid, &req, sizeof(req), rep, sizeof(*rep), 30 * MS);
}

static void plant_stop(void)
{
    if (plant() == -1) { td_log("interlock", "stop_failed", "reason=plant_unreachable"); return; }
    td_arm_cmd_req_t req;
    td_ack_rep_t rep;
    memset(&req, 0, sizeof(req));
    td_hdr_init(&req.hdr, TD_MSG_ARM_CMD, sizeof(req), ++seq);
    req.op = TD_ARM_STOP;
    int r = td_send(plant_coid, &req, sizeof(req), &rep, sizeof(rep), 30 * MS);
    td_log("interlock", "plant_stop", "result=%d", r == 0 ? rep.status : errno);
}

static int scale_read(td_scale_sample_t *s)
{
    if (scale_fd == -1) scale_fd = open(TD_SCALE_PATH, O_RDONLY);
    if (scale_fd == -1) return -1;
    int r = devctl(scale_fd, TD_DCMD_SCALE_READ, s, sizeof(*s), NULL);
    if (r != EOK) { close(scale_fd); scale_fd = -1; return -1; }
    return 0;
}

/* ---------- sensor sampler thread ----------
 * The interlock's server thread answers heartbeats, permit checks and its own supervision tick. It must never wait
 * on a sensor: a dead load cell makes /dev/scale block for up to its 100 ms plant budget per read, and a blocked
 * safety monitor stops answering the controller (found while fixing the phase D intermittent failure, see
 * docs/evidence/phase-d-intermittent.md). So a separate thread samples the plant status, the kit barcodes and the
 * scale on its OWN connections, and keeps the last good reading with the time it was taken. Plant status and kit
 * are sampled every SAMPLE_NS; the scale only while ARMED, every 2nd cycle (50 ms, the old supervision rate):
 * /dev/scale serves one read at a time and a dead load cell holds each read for 100 ms, so sampling it while idle
 * would starve the controller's and the tests' own scale reads. Arming takes one direct scale read instead.
 * Supervision then applies ONE bounded-freshness rule per source, from those timestamps:
 *   plant status / kit : the last good read must be at most PLANT_FRESH_NS (200 ms) old, else "unreadable" (trip)
 *   scale              : age of the last good sample (driver age + time since our read) at most max_scale_age
 *                        (500 ms); a driver FAULT (>= 3 consecutive failed reads) trips at once.
 * Measurement reads (tare, gross, kit at VERIFY_MASS) are still taken directly, on demand, and must be VALID. */
#define SAMPLE_NS (25 * MS)
static struct {
    pthread_mutex_t m;
    td_arm_status_rep_t st;  uint64_t st_ns;     /* last good plant status, when it was read (0 = never) */
    td_kit_rep_t        kit; uint64_t kit_ns;    /* last good kit read */
    td_scale_sample_t   sc;  uint64_t sc_ns;     /* last scale driver answer that was not FAULT, when it was read */
    uint32_t            sc_flags_now;            /* flags of the most recent scale answer (FAULT shows here at once) */
    uint64_t n_samples, n_plant_fail, n_scale_fail, max_cycle_ns;
} SMP = { .m = PTHREAD_MUTEX_INITIALIZER, .sc_flags_now = TD_SCALE_F_FAULT };

static void *sampler(void *arg)
{
    int prio = *(int *)arg;
    struct sched_param sp = { .sched_priority = prio };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    int coid = -1, fd = -1;
    uint32_t sseq = 1u << 24;                    /* own sequence space, distinct from the server thread's */
    unsigned cycle = 0;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (;;) {
        next.tv_nsec += (long)SAMPLE_NS;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        uint64_t t0 = td_now_ns();
        if (coid == -1) coid = name_open(TD_PLANT_NAME, 0);
        td_simple_req_t req;
        td_arm_status_rep_t st; td_kit_rep_t kit;
        int ps = -1, ks = -1;
        if (coid != -1) {
            td_hdr_init(&req.hdr, TD_MSG_ARM_STATUS, sizeof(req), ++sseq);
            ps = td_send(coid, &req, sizeof(req), &st, sizeof(st), 30 * MS);
            if (ps == -1 && (errno == ESRCH || errno == EBADF)) { name_close(coid); coid = -1; }
        }
        uint64_t t_ps = td_now_ns();
        if (coid != -1) {
            td_hdr_init(&req.hdr, TD_MSG_KIT_READ, sizeof(req), ++sseq);
            ks = td_send(coid, &req, sizeof(req), &kit, sizeof(kit), 30 * MS);
        }
        uint64_t t_ks = td_now_ns();
        td_scale_sample_t sc;
        int ss = -2;                                           /* -2 = not sampled this cycle */
        if (K.state == TD_ILK_ARMED && (++cycle & 1) == 0) {  /* K.state: aligned word written by the server thread */
            if (fd == -1) fd = open(TD_SCALE_PATH, O_RDONLY);
            ss = fd == -1 ? -1 : devctl(fd, TD_DCMD_SCALE_READ, &sc, sizeof(sc), NULL);
            if (fd != -1 && ss != EOK) { close(fd); fd = -1; }
        }
        uint64_t t_sc = td_now_ns();
        pthread_mutex_lock(&SMP.m);
        SMP.n_samples++;
        if (ps == 0) { SMP.st = st; SMP.st_ns = t_ps; } else SMP.n_plant_fail++;
        if (ks == 0) { SMP.kit = kit; SMP.kit_ns = t_ks; }
        if (ss == -2) { /* scale not sampled this cycle */ }
        else if (ss == EOK) {
            SMP.sc_flags_now = sc.flags;
            if (!(sc.flags & TD_SCALE_F_FAULT) && (sc.flags & (TD_SCALE_F_VALID | TD_SCALE_F_STALE))) { SMP.sc = sc; SMP.sc_ns = t_sc; }
            if (sc.flags != TD_SCALE_F_VALID) SMP.n_scale_fail++;
        } else { SMP.sc_flags_now = TD_SCALE_F_FAULT; SMP.n_scale_fail++; }
        if (t_sc - t0 > SMP.max_cycle_ns) SMP.max_cycle_ns = t_sc - t0;
        pthread_mutex_unlock(&SMP.m);
    }
    return NULL;
}

/* Gather inputs for a given order hash from independent sources (the sampler's timestamped readings). */
static void gather(uint64_t hash, td_ilk_inputs_t *in, char *kit_detail, size_t kn)
{
    memset(in, 0, sizeof(*in));
    in->request_hash = hash;
    approved_t *a = find_approved(hash);
    if (!a && K.state == TD_ILK_ARMED && hash == K.order_hash) {
        /* while armed the approval is held for the current order (consumed only at DISARM) */
        for (int i = 0; i < MAX_APPROVED; i++) if (APPROVED[i].used && APPROVED[i].hash == hash) a = &APPROVED[i];
    }
    in->rule_pass_hash = a ? a->hash : 0;

    if (K.state != TD_ILK_ARMED) {
        /* arming decision: one direct scale read (the sampler reads the scale only while armed) */
        td_scale_sample_t d;
        int r = scale_read(&d);
        pthread_mutex_lock(&SMP.m);
        if (r == 0) {
            SMP.sc_flags_now = d.flags;
            if (!(d.flags & TD_SCALE_F_FAULT) && (d.flags & (TD_SCALE_F_VALID | TD_SCALE_F_STALE))) { SMP.sc = d; SMP.sc_ns = td_now_ns(); }
        } else SMP.sc_flags_now = TD_SCALE_F_FAULT;
        pthread_mutex_unlock(&SMP.m);
    }
    pthread_mutex_lock(&SMP.m);
    td_arm_status_rep_t st = SMP.st; uint64_t st_ns = SMP.st_ns;
    td_kit_rep_t kit = SMP.kit;      uint64_t kit_ns = SMP.kit_ns;
    td_scale_sample_t sc = SMP.sc;   uint64_t sc_ns = SMP.sc_ns; uint32_t scf = SMP.sc_flags_now;
    pthread_mutex_unlock(&SMP.m);
    uint64_t now = td_now_ns();
    st_last_ns = st_ns;

    int kr = a && kit_ns && now - kit_ns <= PLANT_FRESH_NS;
    if (kr) {
        const char *why = td_kit_check(&a->order, kit.drug, kit.diluent, today);
        in->kit_ok = why == NULL;
        snprintf(kit_detail, kn, "%s", why ? why : "kit ok");
    } else {
        snprintf(kit_detail, kn, "%s", a ? "kit unreadable" : "no approved order");
    }
    int ps = st_ns && now - st_ns <= PLANT_FRESH_NS;
    in->sash_closed = ps && st.sash_closed;
    in->plunger_active = ps ? (int)st.plunger_active : 1;   /* unreadable plant: assume moving */
    in->force_mn = ps ? st.force_mn : INT32_MAX;
    in->ctrl_safety_state = td_sm_is_safety(ctrl_state);
    if (sc_ns && !(scf & TD_SCALE_F_FAULT)) {
        in->scale_valid = 1;
        in->scale_age_ns = sc.age_ns + (now - sc_ns);          /* age of the last good sample, as of now */
        if (sc.flags == TD_SCALE_F_STALE) n_scale_stale_tolerated++;
    }
    if (K.state != TD_ILK_ARMED && scf != TD_SCALE_F_VALID) in->scale_valid = 0;   /* arming needs a VALID sample now */
    in->hb_age_ns = last_hb_ns ? now - last_hb_ns : UINT64_MAX;
}

static void fill(td_ilk_rep_t *rep, uint32_t reasons, const char *detail)
{
    rep->ilk_state = K.state;
    rep->reasons = reasons;
    rep->permit_seq = K.permit_seq;
    rep->order_hash = K.order_hash;
    rep->permit_expiry_ns = K.permit_expiry_ns;
    rep->n_arms = K.n_arms; rep->n_trips = K.n_trips;
    rep->n_permit_ok = K.n_permit_ok; rep->n_permit_denied = K.n_permit_denied;
    rep->n_identity_rejects = n_identity_rejects;
    if (detail) snprintf(rep->detail, sizeof(rep->detail), "%s", detail);
}

static int allowed(rcvid_t rcvid, const struct _msg_info *info, const char *names, const char *what)
{
    if (td_sender_is(info, names)) return 1;
    char who[160];
    n_identity_rejects++;
    td_log("interlock", "identity_reject", "msg=%s pid=%d sender=\"%s\" allowed=\"%s\"", what, info->pid,
           td_sender_desc(info, who, sizeof(who)), names);
    MsgError(rcvid, EPERM);
    return 0;
}

static void supervise(void)
{
    if (K.state != TD_ILK_ARMED) return;
    td_ilk_inputs_t in;
    char kd[64];
    gather(K.order_hash, &in, kd, sizeof(kd));
    uint32_t v = td_ilk_supervise(&K, &in, &LIM, td_now_ns());
    if (v) {
        char rs[160];
        /* log the inputs that tripped, so every trip is explainable from the log alone (ages in ms; UINT64_MAX = never) */
        td_log("interlock", "trip", "reasons=%s kit=\"%s\" order_hash=0x%016" PRIx64 " plant_read_fail=%" PRIu64 " scale_stale_tolerated=%" PRIu64
               " hb_age_ms=%lld scale_valid=%d scale_age_ms=%lld plant_age_ms=%lld sash_closed=%d plunger_active=%d force_mn=%d ctrl_safety=%d",
               td_ilk_reason_str(v, rs, sizeof(rs)), kd, K.order_hash, SMP.n_plant_fail, n_scale_stale_tolerated,
               in.hb_age_ns == UINT64_MAX ? -1LL : (long long)(in.hb_age_ns / MS), in.scale_valid,
               (long long)(in.scale_age_ns / MS), plant_age_ms(), in.sash_closed, in.plunger_active, in.force_mn, in.ctrl_safety_state);
        plant_stop();
    }
}

/* Diagnostics: log any request this single-threaded server took more than 2 ms to handle (receive to end of handling).
 * A slow reply here delays every client queued behind it, including the controller's 20 ms loop. */
static void slow_handler(const char *what, uint64_t t0)
{
    uint64_t d = td_now_ns() - t0;
    if (d > 2000000ull) td_log("interlock", "slow_handler", "msg=%s ms=%.2f", what, d / 1e6);
}
static void slow_handler_msg(uint16_t type, uint64_t t0)
{
    char t[16];
    snprintf(t, sizeof(t), "0x%x", type);
    slow_handler(t, t0);
}

int main(int argc, char **argv)
{
    int c, tick_prio = 24;   /* safety monitor's periodic check: ABOVE the controller (FIFO 20) and far above Zone B (<= 10) */
    /* Run marker: created at start, removed only by td_start.sh before a deliberate (re)start of the cell. If it already
     * exists, the previous interlock instance died without a deliberate stop (e.g. SLM restarted us): start TRIPPED. */
    const char *marker = "/data/var/truedraw/interlock.run";
    while ((c = getopt(argc, argv, "d:t:P:m:")) != -1) {
        switch (c) {
        case 'd': snprintf(today, sizeof(today), "%s", optarg); break;   /* YYYY-MM for expiry checks */
        case 't': tolerance_ppm = atoi(optarg); break;
        case 'P': tick_prio = atoi(optarg); break;
        case 'm': marker = optarg; break;
        default: fprintf(stderr, "usage: %s [-d YYYY-MM] [-t tolerance_ppm] [-P tick_priority] [-m run_marker]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    if (!today[0]) {
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(today, sizeof(today), "%Y-%m", &tm);
    }
    td_ilk_init(&K);
    name_attach_t *att = name_attach(NULL, TD_ILK_NAME, 0);
    if (!att) { perror("interlock: name_attach"); return EXIT_FAILURE; }
    if (td_tick_timer(att->chid, TICK_NS, tick_prio) == -1) { perror("interlock: timer"); return EXIT_FAILURE; }
    /* sensor sampler: just below the supervision tick, above the controller (20) and Zone B (<= 10) */
    static int sampler_prio; sampler_prio = tick_prio - 1;
    pthread_t smp;
    if (pthread_create(&smp, NULL, sampler, &sampler_prio) != 0) { perror("interlock: sampler"); return EXIT_FAILURE; }
    td_log_async();      /* the safety monitor must never block on a log-file write */
    td_identity_init("interlock");
    int restarted = access(marker, F_OK) == 0;
    int mfd = open(marker, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (mfd == -1) td_log("interlock", "marker_failed", "path=%s errno=%d (a later restart would not be detected)", marker, errno);
    else { dprintf(mfd, "%d\n", (int)getpid()); close(mfd); }
    if (restarted) {
        /* Safety authority was lost and has come back. Memory of approvals/permits is gone, which already blocks arming;
         * TRIPPED adds the deliberate, logged operator reset before the cell can be used again. Stop the plant too. */
        td_ilk_trip(&K, TD_ILK_R_RESTARTED);
        td_log("interlock", "restarted", "prior_instance=died marker=%s state=%s reasons=ILK_RESTARTED (operator reset required)", marker, td_ilk_state_str(K.state));
        plant_stop();
    }
    int base_prio = 0; { struct sched_param bp; int pol; if (pthread_getschedparam(pthread_self(), &pol, &bp) == 0) base_prio = bp.sched_priority; }
    td_log("interlock", "start", "restarted=%d state=%s tick_ms=%llu max_hb_ms=%llu max_scale_age_ms=%llu permit_ttl_ms=%llu today=%s tolerance_ppm=%d max_force_mn=%d tick_prio=%d base_prio=%d",
           restarted, td_ilk_state_str(K.state), TICK_NS / MS, LIM.max_hb_age_ns / MS, LIM.max_scale_age_ns / MS,
           LIM.permit_ttl_ns / MS, today, tolerance_ppm, LIM.max_force_mn, tick_prio, base_prio);

    for (;;) {
        rx_buf_t msg;
        struct _msg_info info;
        struct _pulse pulse;
        size_t len;
        rcvid_t rcvid = td_server_receive(att->chid, &msg, sizeof(msg), &info, &pulse, &len, "interlock");
        if (rcvid == -1) { perror("interlock: MsgReceive"); break; }
        if (rcvid == 0) { uint64_t p0 = td_now_ns(); if (pulse.code == TD_PULSE_TICK) supervise(); slow_handler("tick", p0); continue; }

        uint64_t now = td_now_ns();
        uint16_t mtype = msg.hdr.type;
        td_ilk_rep_t rep;
        td_reply_prep(&rep, sizeof(rep), &msg.hdr);
        char rs[160];

        switch (msg.hdr.type) {
        case TD_MSG_RULE_RESULT: {
            if (!allowed(rcvid, &info, "rules", "rule_result")) break;
            td_ack_rep_t ack;
            td_reply_prep(&ack, sizeof(ack), &msg.hdr);
            if (msg.rule.verdict == TD_VERDICT_PASS && msg.rule.order_hash == td_order_hash(&msg.rule.order)) {
                int slot = -1;
                for (int i = 0; i < MAX_APPROVED; i++) if (!APPROVED[i].used || APPROVED[i].consumed) { slot = i; break; }
                if (slot < 0) slot = 0;
                APPROVED[slot] = (approved_t){ .used = 1, .consumed = 0, .hash = msg.rule.order_hash, .order = msg.rule.order };
                td_log("interlock", "rule_pass", "order=%s order_hash=0x%016" PRIx64, msg.rule.order.order_id, msg.rule.order_hash);
            } else {
                ack.status = EINVAL;
                td_log("interlock", "rule_result_ignored", "order=%s verdict=%u", msg.rule.order.order_id, msg.rule.verdict);
            }
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            break;
        }
        case TD_MSG_ARM_REQUEST: {
            if (!allowed(rcvid, &info, "controller", "arm_request")) break;
            td_ilk_inputs_t in;
            char kd[64];
            gather(msg.oh.order_hash, &in, kd, sizeof(kd));
            uint32_t b = td_ilk_try_arm(&K, &in, &LIM, now);
            rep.status = b ? EPERM : EOK;
            fill(&rep, b, kd);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            td_log("interlock", b ? "arm_refused" : "armed", "order_hash=0x%016" PRIx64 " permit_seq=%u reasons=%s kit=\"%s\"",
                   msg.oh.order_hash, K.permit_seq, td_ilk_reason_str(b, rs, sizeof(rs)), kd);
            break;
        }
        case TD_MSG_HEARTBEAT:
            if (!allowed(rcvid, &info, "controller", "heartbeat")) break;
            last_hb_ns = now;
            ctrl_state = msg.hb.ctrl_state;
            fill(&rep, K.trip_reason, NULL);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        case TD_MSG_PERMIT_CHECK: {
            if (!allowed(rcvid, &info, "arm_resmgr", "permit_check")) break;
            uint32_t r = td_ilk_permit_check(&K, msg.permit.order_hash, msg.permit.permit_seq, now);
            rep.status = r ? EPERM : EOK;
            fill(&rep, r, NULL);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            if (r) td_log("interlock", "permit_denied", "order_hash=0x%016" PRIx64 " permit_seq=%u reasons=%s",
                          msg.permit.order_hash, msg.permit.permit_seq, td_ilk_reason_str(r, rs, sizeof(rs)));
            break;
        }
        case TD_MSG_ILK_STATUS:
            fill(&rep, K.state == TD_ILK_TRIPPED ? K.trip_reason : 0, NULL);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        case TD_MSG_ILK_RESET: {
            if (!allowed(rcvid, &info, "tdctl", "ilk_reset")) break;
            msg.reset.operator_id[TD_ID_LEN - 1] = 0;
            uint32_t prior = K.trip_reason;
            int r = td_ilk_reset(&K, msg.reset.operator_id);
            rep.status = r ? EINVAL : EOK;
            fill(&rep, prior, NULL);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            td_log("interlock", r ? "reset_refused" : "reset", "operator=\"%s\" prior_reasons=%s state=%s",
                   msg.reset.operator_id, td_ilk_reason_str(prior, rs, sizeof(rs)), td_ilk_state_str(K.state));
            break;
        }
        case TD_MSG_DISARM: {
            if (!allowed(rcvid, &info, "controller", "disarm")) break;
            if (K.state == TD_ILK_ARMED && msg.oh.order_hash == K.order_hash) td_ilk_disarm(&K);
            for (int i = 0; i < MAX_APPROVED; i++)
                if (APPROVED[i].used && APPROVED[i].hash == msg.oh.order_hash) APPROVED[i].consumed = 1;
            fill(&rep, 0, NULL);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            td_log("interlock", "disarm", "order_hash=0x%016" PRIx64 " approval_consumed=1 state=%s", msg.oh.order_hash, td_ilk_state_str(K.state));
            break;
        }
        case TD_MSG_RECORD_TARE: {
            if (!allowed(rcvid, &info, "controller", "record_tare")) break;
            td_tare_rep_t tr;
            td_reply_prep(&tr, sizeof(tr), &msg.hdr);
            td_arm_status_rep_t pst;
            td_scale_sample_t s;
            if (K.state != TD_ILK_ARMED || K.order_hash != msg.oh.order_hash) { tr.status = EPERM; snprintf(tr.detail, sizeof(tr.detail), "not armed for this order"); }
            else if (plant_status(&pst) != 0) { tr.status = EIO; snprintf(tr.detail, sizeof(tr.detail), "plant unreadable"); }
            else if (pst.station != TD_STN_SCALE || pst.moving || pst.plunger_active || pst.syringe_ul != 0) {
                tr.status = EINVAL;
                snprintf(tr.detail, sizeof(tr.detail), "not an empty syringe at rest on the scale (stn=%u ul=%d)", pst.station, pst.syringe_ul);
            } else if (scale_read(&s) != 0 || s.flags != TD_SCALE_F_VALID) { tr.status = EIO; snprintf(tr.detail, sizeof(tr.detail), "scale not VALID"); }
            else { tare_ug = s.mass_ug; tare_hash = msg.oh.order_hash; tr.tare_ug = s.mass_ug; tr.scale_flags = s.flags; snprintf(tr.detail, sizeof(tr.detail), "tare recorded"); }
            MsgReply(rcvid, EOK, &tr, sizeof(tr));
            td_log("interlock", "tare", "order_hash=0x%016" PRIx64 " status=%d tare_ug=%" PRId64 " detail=\"%s\"", msg.oh.order_hash, tr.status, tr.tare_ug, tr.detail);
            break;
        }
        case TD_MSG_VERIFY_MASS: {
            if (!allowed(rcvid, &info, "controller", "verify_mass")) break;
            td_verify_mass_rep_t vr;
            td_reply_prep(&vr, sizeof(vr), &msg.hdr);
            approved_t *a = NULL;
            for (int i = 0; i < MAX_APPROVED; i++) if (APPROVED[i].used && APPROVED[i].hash == msg.oh.order_hash) a = &APPROVED[i];
            td_scale_sample_t s;
            int sr = scale_read(&s);
            td_kit_rep_t kit;
            if (plant_kit(&kit) == 0) { memcpy(vr.kit_drug, kit.drug, TD_BARCODE_LEN); memcpy(vr.kit_diluent, kit.diluent, TD_BARCODE_LEN); }
            vr.kit_drug[TD_BARCODE_LEN - 1] = vr.kit_diluent[TD_BARCODE_LEN - 1] = 0;
            td_grav_t g;
            memset(&g, 0, sizeof(g));
            if (!a || K.state != TD_ILK_ARMED || K.order_hash != msg.oh.order_hash) vr.status = EPERM;
            else if (tare_hash != msg.oh.order_hash || tare_ug <= 0) vr.status = ENODATA;          /* no own tare: never PASS */
            else if (sr != 0 || s.flags != TD_SCALE_F_VALID) { vr.status = EIO; vr.scale_flags = sr == 0 ? s.flags : 0; }
            else {
                /* independent software cross-check: expected from the APPROVED order (its copy, not the controller's),
                 * tare and gross from the interlock's OWN reads of /dev/scale */
                int gr = td_grav_eval(&g, tare_ug, s.mass_ug, a->order.final_volume_ul, TD_GRAV_DENSITY_ASSUMED_UG_PER_UL,
                                      tolerance_ppm, TD_GRAV_UNCERTAINTY_UG);
                vr.status = gr == 0 ? EOK : EINVAL;
                vr.pass = (uint32_t)g.pass;
                vr.expected_ug = tare_ug + g.expected_net_ug;
                vr.measured_ug = s.mass_ug;
                vr.tolerance_ug = g.tolerance_ug;
                vr.scale_flags = s.flags;
                vr.tare_ug = g.tare_ug; vr.net_ug = g.net_ug; vr.expected_net_ug = g.expected_net_ug; vr.est_volume_nl = g.est_volume_nl;
                vr.uncertainty_ug = g.uncertainty_ug; vr.deviation_ppm = g.deviation_ppm; vr.tolerance_ppm = g.tolerance_ppm;
                vr.density_ug_per_ul = g.density_ug_per_ul;
            }
            MsgReply(rcvid, EOK, &vr, sizeof(vr));
            td_log("interlock", "verify_mass", "order_hash=0x%016" PRIx64 " status=%d pass=%u tare_ug=%" PRId64 " gross_ug=%" PRId64 " net_ug=%" PRId64
                   " expected_net_ug=%" PRId64 " deviation_ppm=%d tolerance_ppm=%d uncertainty_ug=%" PRId64 " density_ug_per_ul=%d(%s) tolerance=ENGINEERING",
                   msg.oh.order_hash, vr.status, vr.pass, vr.tare_ug, vr.measured_ug, vr.net_ug, vr.expected_net_ug, vr.deviation_ppm,
                   vr.tolerance_ppm, vr.uncertainty_ug, TD_GRAV_DENSITY_ASSUMED_UG_PER_UL, TD_GRAV_DENSITY_STATUS);
            if (vr.status == EOK && !vr.pass) { td_ilk_trip(&K, TD_ILK_R_MASS); plant_stop(); }
            break;
        }
        default:
            MsgError(rcvid, ENOSYS);
            break;
        }
        slow_handler_msg(mtype, now);
    }
    return EXIT_FAILURE;
}
