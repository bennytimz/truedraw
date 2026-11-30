/*
 * TrueDraw controller: SCHED_FIFO fixed-rate loop driving the state machine (core/td_sm.c).
 *
 * - Control thread: SCHED_FIFO at -P priority, period -p ms, absolute-deadline clock_nanosleep.
 *   Each tick: read /dev/arm status, heartbeat the interlock (every 5th tick), step the state.
 * - Status thread: serves TD_CTRL_NAME (status + operator ACK) at normal priority so IPC from
 *   tools can never stall the loop. Shared state is guarded by a mutex.
 * - The controller holds a permit but cannot validate or extend it: /dev/arm asks the interlock.
 * - Every transition goes through td_sm_go(); rejected transitions are counted and logged.
 * - It never auto-resumes: safety states wait for an operator ACK, then reconcile.
 * - Journal (core/td_journal.c, on /data = Power-Safe qnx6): "begin" is made durable BEFORE the first motion of
 *   an order, every later transition is recorded, "end" closes it. After a crash and restart (SLM supervises
 *   this process), an open order in the journal sends the controller to FAULT -> automatic reconciliation
 *   (no motion) -> QUARANTINE, which needs an operator. Motion never resumes from the journal.
 */
#include <errno.h>
#include <stdarg.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_server.h"
#include "td_sm.h"
#include "td_arm_dev.h"
#include "td_scale_dev.h"
#include "td_interlock.h"
#include "td_journal.h"
#include "td_grav.h"
#ifndef TD_SW_VERSION
#define TD_SW_VERSION "dev"
#endif
#include <sys/stat.h>

#define TD_JOURNAL_PATH TD_VAR "/journal/controller.jnl"

#define MS UINT64_C(1000000)
#define PLUNGER_RATE_UL_S   5000
#define FORCE_LIMIT_MN      TD_PLUNGER_FORCE_LIMIT_MN   /* above this while the plunger moves => occlusion/stuck: SAFE_STOP (engineering threshold, td_ipc.h) */
#define STEP_TIMEOUT_NS     (20000 * MS)
#define ILK_STATE_UNKNOWN 0xFFFFFFFFu   /* interlock did not answer: never treated as ARMED */
#define SETTLE_NS           (200 * MS)
#define ARM_RETRY_NS        (1000 * MS)
#define STABLE_WINDOW_NS    (500 * MS)  /* weighing: the scale must be stable over this window ...           */
#define STABLE_SPREAD_UG    20000       /* ... max-min <= 20 mg (engineering threshold; plant noise is +-2 mg) */

static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static td_sm_t SM;
static td_journal_t J = { .fd = -1 };

/* ---------- journal writer thread ----------
 * The 20 ms SCHED_FIFO loop never calls write()/fsync(): it queues records (non-blocking) and a normal-priority
 * writer thread appends + fsyncs them in order. "durable" = number of queued records known to be on disk.
 * Motion for an order starts only once its "begin" record is durable (VERIFY_KIT waits, never blocks). */
#define JQ_N 128
static struct {
    pthread_mutex_t m;
    pthread_cond_t  cv;
    char     line[JQ_N][TD_JOURNAL_LINE];
    uint64_t t_ns[JQ_N];
    uint64_t queued, written, durable;   /* tickets: 1..queued */
    uint64_t max_depth, errors;
    int      failed;
} JQ = { .m = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

/* Queue one record. 0 ok (ticket in *ticket), -1 if the queue is full or the writer has failed. */
static int jpush_t(uint64_t *ticket, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int jpush_t(uint64_t *ticket, const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&JQ.m);
    if (JQ.failed || J.fd == -1 || JQ.queued - JQ.written >= JQ_N) { JQ.errors++; pthread_mutex_unlock(&JQ.m); errno = JQ.failed ? EIO : ENOSPC; return -1; }
    unsigned i = (unsigned)(JQ.queued % JQ_N);
    va_start(ap, fmt); vsnprintf(JQ.line[i], TD_JOURNAL_LINE, fmt, ap); va_end(ap);
    JQ.t_ns[i] = td_now_ns();
    JQ.queued++;
    if (JQ.queued - JQ.written > JQ.max_depth) JQ.max_depth = JQ.queued - JQ.written;
    if (ticket) *ticket = JQ.queued;
    pthread_cond_signal(&JQ.cv);
    pthread_mutex_unlock(&JQ.m);
    return 0;
}
#define jpush(...) jpush_t(NULL, __VA_ARGS__)

static uint64_t jdurable(int *failed)
{
    pthread_mutex_lock(&JQ.m);
    uint64_t d = JQ.durable;
    if (failed) *failed = JQ.failed;
    pthread_mutex_unlock(&JQ.m);
    return d;
}

static void *journal_writer(void *arg)
{
    (void)arg;
    char line[TD_JOURNAL_LINE];
    for (;;) {
        pthread_mutex_lock(&JQ.m);
        while (JQ.written == JQ.queued) pthread_cond_wait(&JQ.cv, &JQ.m);
        unsigned i = (unsigned)(JQ.written % JQ_N);
        memcpy(line, JQ.line[i], sizeof(line));
        uint64_t t = JQ.t_ns[i];
        pthread_mutex_unlock(&JQ.m);
        int r = td_journal_append(&J, t, "%s", line);        /* write + fsync, outside every lock */
        pthread_mutex_lock(&JQ.m);
        JQ.written++;
        if (r == 0) JQ.durable = JQ.written; else { JQ.failed = 1; JQ.errors++; }
        pthread_mutex_unlock(&JQ.m);
        if (r != 0) td_log("controller", "journal_error", "op=append errno=%d (%s)", errno, strerror(errno));
    }
    return NULL;
}
static struct {
    int      arm_fd, scale_fd, rules, ilk;
    uint32_t seq;
    uint64_t period_ns;
    int      prio;
    /* current order */
    int      have_order;
    td_order_t order;
    td_rule_result_t res;
    int32_t  recon_ul;
    int32_t  vial_mg;
    td_permit_t permit;
    /* step sequencing */
    int      step;
    uint64_t step_start_ns, state_entry_ns, next_poll_ns;
    int      cmd_sent;
    int      begun;               /* journal has an open "begin" for the current order */
    uint64_t begin_ticket;        /* journal ticket of the pending "begin" (0 = none) */
    uint64_t begin_wait_ns;
    int64_t  tare_ug;             /* controller's own tare reading */
    char     lib_version[32];
    uint64_t late_hist[8], max_exec_ns;
    int      post_restart;        /* journal showed an interrupted order at start-up */
    int      idle_blocked_logged;
    int32_t  plunger_target_ul;   /* syringe volume a plunger step must reach to count as done */
    td_arm_dev_status_t arm;
    int      arm_ok;
    uint32_t ilk_state;
    int      hb_fail;               /* consecutive unanswered heartbeats */
    /* measurement */
    int64_t  measured_ug;
    int64_t  w_min, w_max; int w_n;
    /* operator */
    int      ack_pending;
    char     ack_operator[TD_ID_LEN];
    /* stats */
    uint64_t ticks, overruns, max_late_ns;
    /* current timing window (operator-resettable); the since-start counters above are never reset */
    uint64_t w_start_ns, w_ticks, w_overruns, w_max_late_ns, w_max_exec_ns, w_hist[8];
    uint64_t worst_log_ns, worst_lock_ns, worst_ipc_ns, worst_scale_ns, worst_arm_ns; uint32_t worst_state, n_resets;
    uint64_t worst_t0_ns, worst_t1_ns;   /* [wake-up deadline, end] of the slowest tick: matched against guest stalls */
    uint64_t worst_stall_ns;             /* host pause inside the slowest tick, SETTLED 100 ms after that tick, while the
                                          * 64-entry stall ring still holds it (later lookups could miss it: 2026-11-30) */
    int      worst_stall_pending;
    int      reset_req;                  /* operator asked for a new window: applied by the loop at its next tick */
    char     reset_operator[TD_ID_LEN];
    char     last_event[96];
} C = { .arm_fd = -1, .scale_fd = -1, .rules = -1, .ilk = -1, .period_ns = 20 * MS, .prio = 20 };

/* time the loop thread spends blocked in device calls (loop diagnostics: where did a slow tick go?) */
static uint64_t dev_arm_ns, dev_scale_ns;
static void slow_call(const char *what, uint64_t t0);
static int timed_devctl(uint64_t *acc, int fd, int dcmd, void *data, size_t n, int *info)
{
    uint64_t t0 = td_now_ns();
    int r = devctl(fd, dcmd, data, n, info);
    *acc += td_now_ns() - t0;
    slow_call(acc == &dev_arm_ns ? "/dev/arm" : "/dev/scale", t0);
    return r;
}


/* ---------------- guest-stall probe ----------------
 * One thread per CPU, pinned with a runmask, SCHED_FIFO 60: above every TrueDraw thread (controller loop 20, interlock
 * check 24). It sleeps 1 ms at a time. If it wakes more than STALL_MIN_NS later than asked, that CPU ran nothing at all
 * for that long: no guest thread of any priority could have pre-empted a priority-60 thread, so the virtual CPU itself
 * was not running (the host, i.e. QEMU/KVM under WSL2/Hyper-V, paused it). Each stall is kept as an interval; a slow
 * tick's time is then split into "guest was paused" and real time spent in IPC or device calls.
 * Cost: about 1000 wake-ups per second per CPU, a few microseconds each. */
#include <sys/neutrino.h>
#include <sys/syspage.h>
#define STALL_PERIOD_NS (1 * MS)
#define STALL_MIN_NS    (2 * MS)
#define STALL_RING      64
#define STALL_MAXCPU    4
static struct { uint64_t s, e; } stall_ring[STALL_MAXCPU][STALL_RING];
static uint32_t stall_n[STALL_MAXCPU];
static int      stall_ncpu;
static uint64_t stall_count, stall_max_ns;            /* since start */
static uint64_t stall_w_count, stall_w_max_ns;        /* current window */
static void *stall_probe(void *arg)
{
    int cpu = (int)(intptr_t)arg;
    ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << cpu));
    uint64_t prev = td_now_ns();
    for (;;) {
        struct timespec ts = { 0, STALL_PERIOD_NS };
        clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, NULL);
        uint64_t now = td_now_ns(), gap = now - prev;
        if (gap > STALL_PERIOD_NS + STALL_MIN_NS) {
            uint32_t i = __atomic_load_n(&stall_n[cpu], __ATOMIC_RELAXED) % STALL_RING;
            uint64_t d = gap - STALL_PERIOD_NS;
            stall_ring[cpu][i].s = prev + STALL_PERIOD_NS; stall_ring[cpu][i].e = now;
            __atomic_store_n(&stall_n[cpu], stall_n[cpu] + 1, __ATOMIC_RELEASE);
            __atomic_add_fetch(&stall_count, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&stall_w_count, 1, __ATOMIC_RELAXED);
            if (d > stall_max_ns) stall_max_ns = d;
            if (d > stall_w_max_ns) stall_w_max_ns = d;
        }
        prev = now;
    }
    return NULL;
}
static void stall_start(void)
{
    stall_ncpu = _syspage_ptr->num_cpu < STALL_MAXCPU ? _syspage_ptr->num_cpu : STALL_MAXCPU;
    pthread_attr_t a;
    struct sched_param sp = { .sched_priority = 60 };
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_FIFO);
    pthread_attr_setschedparam(&a, &sp);
    for (int c = 0; c < stall_ncpu; c++) { pthread_t t; pthread_create(&t, &a, stall_probe, (void *)(intptr_t)c); }
}
static uint64_t stall_overlap(uint64_t t0, uint64_t t1);
/* Host pause inside the window's slowest tick: the settled value, or (within 100 ms of that tick) a fresh lookup. Call with mtx held. */
static uint64_t worst_stall_now(void)
{
    return !C.worst_t1_ns ? 0 : C.worst_stall_pending ? stall_overlap(C.worst_t0_ns, C.worst_t1_ns) : C.worst_stall_ns;
}
/* Longest time within [t0, t1] during which some CPU of the guest was not running (max over CPUs). */
static uint64_t stall_overlap(uint64_t t0, uint64_t t1)
{
    uint64_t best = 0;
    for (int c = 0; c < stall_ncpu; c++) {
        uint32_t n = __atomic_load_n(&stall_n[c], __ATOMIC_ACQUIRE), k = n < STALL_RING ? n : STALL_RING;
        uint64_t sum = 0;
        for (uint32_t j = 0; j < k; j++) {
            uint64_t s = stall_ring[c][(n - 1 - j) % STALL_RING].s, e = stall_ring[c][(n - 1 - j) % STALL_RING].e;
            if (e <= t0) continue;
            uint64_t lo = s > t0 ? s : t0, hi = e < t1 ? e : t1;
            if (hi > lo) sum += hi - lo;
        }
        if (sum > best) best = sum;
    }
    return best;
}

static void event(const char *ev, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void event(const char *ev, const char *fmt, ...)
{
    char body[256];
    va_list ap;
    va_start(ap, fmt); vsnprintf(body, sizeof(body), fmt, ap); va_end(ap);
    td_log("controller", ev, "state=%s order=%s %s", td_state_str(SM.state), C.have_order ? C.order.order_id : "-", body);
    snprintf(C.last_event, sizeof(C.last_event), "%.20s %.72s", ev, body);
}

static void go(uint32_t to, const char *reason)
{
    uint32_t from = SM.state;
    if (td_sm_go(&SM, to) != 0) {
        td_log("controller", "transition_rejected", "from=%s to=%s reason=\"%s\"", td_state_str(from), td_state_str(to), reason);
        return;
    }
    C.step = 0; C.cmd_sent = 0;
    C.ack_pending = 0;            /* an acknowledgement applies only to the state it was given in */
    C.state_entry_ns = C.step_start_ns = td_now_ns();
    td_log("controller", "transition", "from=%s to=%s order=%s reason=\"%s\"", td_state_str(from), td_state_str(to),
           C.have_order ? C.order.order_id : "-", reason);
    if (C.begun && jpush("ev=state order=%s from=%s to=%s syringe_ul=%d station=%u reason=\"%.120s\"",
                                     C.order.order_id, td_state_str(from), td_state_str(to), C.arm.syringe_ul, C.arm.station, reason) == -1)
        td_log("controller", "journal_error", "op=state errno=%d (%s)", errno, strerror(errno));
    snprintf(C.last_event, sizeof(C.last_event), "%s->%s %s", td_state_str(from), td_state_str(to), reason);
}

/* Diagnostics: one log line for any single call from the loop that blocks for more than 3 ms, with how much of it a
 * guest stall covered (0 = the guest was running, so the time went to the server or to other guest threads). */
#define SLOW_CALL_NS (3 * MS)
static uint64_t stall_overlap(uint64_t t0, uint64_t t1);
static void slow_call(const char *what, uint64_t t0)
{
    uint64_t t1 = td_now_ns();
    if (t1 - t0 > SLOW_CALL_NS)
        td_log("controller", "slow_call", "to=%s ms=%.2f guest_stall_ms=%.2f state=%s", what, (t1 - t0) / 1e6,
               stall_overlap(t0, t1) / 1e6, td_state_str(SM.state));
}

static int conn(int *coid, const char *name)
{
    if (*coid == -1) *coid = name_open(name, 0);
    return *coid;
}

static int send_ilk(uint16_t type, const void *body, size_t blen, td_ilk_rep_t *rep, size_t req_size)
{
    if (conn(&C.ilk, TD_ILK_NAME) == -1) return -1;
    uint8_t buf[256];
    memset(buf, 0, sizeof(buf));
    td_hdr_init((td_hdr_t *)buf, type, (uint32_t)req_size, ++C.seq);
    if (blen) memcpy(buf + sizeof(td_hdr_t), body, blen);
    uint64_t t0 = td_now_ns();
    int r = td_send(C.ilk, buf, req_size, rep, sizeof(*rep), 15 * MS);
    int e = errno;
    slow_call(type == TD_MSG_HEARTBEAT ? "interlock:heartbeat" : "interlock", t0);
    errno = e;
    if (r == -1 && (errno == ESRCH || errno == EBADF)) { name_close(C.ilk); C.ilk = -1; }
    return r;
}

static int arm_motion(int is_move, uint32_t station, int32_t delta)
{
    int r;
    if (is_move) {
        td_arm_move_t m = { .version = TD_ARM_API_VERSION, .station = station, .permit = C.permit };
        r = timed_devctl(&dev_arm_ns, C.arm_fd, TD_DCMD_ARM_MOVE, &m, sizeof(m), NULL);
    } else {
        td_arm_plunger_t p = { .version = TD_ARM_API_VERSION, .delta_ul = delta, .rate_ul_s = PLUNGER_RATE_UL_S, .permit = C.permit };
        r = timed_devctl(&dev_arm_ns, C.arm_fd, TD_DCMD_ARM_PLUNGER, &p, sizeof(p), NULL);
    }
    return r;
}

static void arm_stop(const char *why)
{
    int r = C.arm_fd == -1 ? EBADF : timed_devctl(&dev_arm_ns, C.arm_fd, TD_DCMD_ARM_STOP, NULL, 0, NULL);
    event("arm_stop", "why=\"%s\" result=%d", why, r);
}

static void journal_end(const char *outcome)
{
    if (!C.begun) return;
    if (jpush("ev=end order=%s outcome=%s state=%s syringe_ul=%d", C.order.order_id, outcome,
                          td_state_str(SM.state), C.arm.syringe_ul) == -1)
        td_log("controller", "journal_error", "op=end errno=%d (%s)", errno, strerror(errno));
    C.begun = 0;
}

/* Consume the interlock approval of an order the controller is abandoning (refused/quarantined). */
static void abandon_order(void)
{
    if (!C.have_order) return;
    journal_end(SM.state == TD_ST_QUARANTINE ? "QUARANTINED" : "ABANDONED");
    td_ilk_rep_t rep;
    uint64_t h = C.res.order_hash;
    if (h) send_ilk(TD_MSG_DISARM, &h, sizeof(h), &rep, sizeof(td_order_hash_req_t));
    memset(&C.permit, 0, sizeof(C.permit));
    C.have_order = 0;
}

static void enter_safe_stop(const char *why)
{
    arm_stop(why);
    go(TD_ST_SAFE_STOP, why);
}

static int read_scale(td_scale_sample_t *s);

/* Stable weighing after the arm reached the scale (step_start_ns = arrival). Samples every tick over
 * STABLE_WINDOW_NS after SETTLE_NS; returns 1 with *out = last sample when stable, 0 while pending,
 * -1 after it has put the controller in a safety state (unstable -> QUARANTINE, no data -> SAFE_STOP). */
static void enter_safe_stop(const char *why);
static int weigh_stable(uint64_t now, int64_t *out)
{
    if (now - C.step_start_ns < SETTLE_NS) { C.w_n = 0; return 0; }
    td_scale_sample_t s;
    if (read_scale(&s) == EOK && s.flags == TD_SCALE_F_VALID) {
        if (C.w_n == 0 || s.mass_ug < C.w_min) C.w_min = s.mass_ug;
        if (C.w_n == 0 || s.mass_ug > C.w_max) C.w_max = s.mass_ug;
        C.w_n++;
        if (C.w_max - C.w_min > STABLE_SPREAD_UG) {
            char why[120];
            event("weigh_unstable", "spread_ug=%" PRId64 " limit_ug=%d samples=%d", C.w_max - C.w_min, STABLE_SPREAD_UG, C.w_n);
            snprintf(why, sizeof(why), "scale unstable/drifting: spread %" PRId64 " ug > %d ug: quarantined", C.w_max - C.w_min, STABLE_SPREAD_UG);
            arm_stop("scale unstable");
            go(TD_ST_QUARANTINE, why);
            return -1;
        }
        if (now - C.step_start_ns >= SETTLE_NS + STABLE_WINDOW_NS) { *out = s.mass_ug; return 1; }
    } else if (now - C.step_start_ns > 2000 * MS) {
        enter_safe_stop("scale data not VALID during weighing");
        return -1;
    }
    return 0;
}

/* A motion step: issue the command once the arm is idle, then wait for completion. Returns 1 when done. */
static int motion_step(int is_move, uint32_t station, int32_t delta, uint64_t now)
{
    if (!C.cmd_sent) {
        if (C.arm.moving || C.arm.plunger_active) return 0;
        int r = arm_motion(is_move, station, delta);
        if (r != EOK) {
            char why[96];
            if (r == EPERM) snprintf(why, sizeof(why), "permit revoked by interlock: %s refused", is_move ? "move" : "plunger");
            else snprintf(why, sizeof(why), "%s command refused: %s", is_move ? "move" : "plunger", strerror(r));
            enter_safe_stop(why);
            return 0;
        }
        C.cmd_sent = 1;
        C.step_start_ns = now;
        if (!is_move) C.plunger_target_ul = C.arm.syringe_ul + delta;
        return 0;
    }
    if (now - C.step_start_ns > STEP_TIMEOUT_NS) { enter_safe_stop("motion step timeout"); return 0; }
    if (C.arm.moving || C.arm.plunger_active) return 0;
    if (is_move && C.arm.station != station) return 0;
    /* Stopped is not done: a plunger stopped early (interlock STOP, fault) never advances the sequence */
    if (!is_move && C.arm.syringe_ul != C.plunger_target_ul) {
        char why[96];
        snprintf(why, sizeof(why), "plunger stopped short: %d of %d uL", C.arm.syringe_ul, C.plunger_target_ul);
        enter_safe_stop(why);
        return 0;
    }
    C.cmd_sent = 0;
    C.step++;
    C.step_start_ns = now;
    return 1;
}

static int read_scale(td_scale_sample_t *s)
{
    if (C.scale_fd == -1) C.scale_fd = open(TD_SCALE_PATH, O_RDONLY);
    return C.scale_fd == -1 ? -1 : timed_devctl(&dev_scale_ns, C.scale_fd, TD_DCMD_SCALE_READ, s, sizeof(*s), NULL);
}

static void tick(uint64_t now)
{
    /* sensing common to every state */
    C.arm_ok = C.arm_fd != -1 && timed_devctl(&dev_arm_ns, C.arm_fd, TD_DCMD_ARM_STATUS, &C.arm, sizeof(C.arm), NULL) == EOK && C.arm.plant_error == 0;
    if (C.ticks % 5 == 0) {
        td_heartbeat_req_t hb = { .ctrl_state = SM.state };
        td_ilk_rep_t rep;
        if (send_ilk(TD_MSG_HEARTBEAT, &hb.ctrl_state, sizeof(hb) - sizeof(td_hdr_t), &rep, sizeof(hb)) == 0) { C.ilk_state = rep.ilk_state; C.hb_fail = 0; }
        else {
            /* The safety authority did not answer. Never keep acting on its last known state: a vanished interlock
             * (no channel) means stop now; a late reply (15 ms timeout) twice in a row (<= 200 ms) means stop. */
            int gone = C.ilk == -1;
            C.hb_fail++;
            if (gone || C.hb_fail >= 2) {
                C.ilk_state = ILK_STATE_UNKNOWN;
                if (SM.state >= TD_ST_RECONSTITUTE && SM.state <= TD_ST_INDEPENDENT_CHECK) {
                    enter_safe_stop(gone ? "interlock unreachable (safety authority lost)" : "interlock heartbeat not answered");
                    return;
                }
            }
        }
    }
    int in_motion_state = SM.state >= TD_ST_RECONSTITUTE && SM.state <= TD_ST_INDEPENDENT_CHECK;
    if (in_motion_state) {
        if (!C.arm_ok) { enter_safe_stop("arm/plant status unavailable"); return; }
        if (C.ilk_state == TD_ILK_TRIPPED) { enter_safe_stop("interlock tripped"); return; }
        if (C.arm.plunger_active && C.arm.force_mn > FORCE_LIMIT_MN) {
            char why[64];
            snprintf(why, sizeof(why), "plunger force %d mN > %d mN (occlusion/stuck)", C.arm.force_mn, FORCE_LIMIT_MN);
            enter_safe_stop(why);
            return;
        }
    }

    switch (SM.state) {
    case TD_ST_BOOT:
        go(TD_ST_SELF_TEST, "boot");
        break;
    case TD_ST_SELF_TEST: {
        if (C.arm_fd == -1) C.arm_fd = open(TD_ARM_PATH, O_RDWR);
        td_scale_sample_t s;
        int scale_ok = read_scale(&s) == EOK && s.flags == TD_SCALE_F_VALID;
        if (C.arm_ok && scale_ok && conn(&C.rules, TD_RULES_NAME) != -1 && conn(&C.ilk, TD_ILK_NAME) != -1) {
            if (J.fd == -1) { go(TD_ST_FAULT, "journal unavailable: no preparation without a durable record"); break; }
            if (J.open_order || !J.chain_ok) {
                /* Restarted with an order still open (or a damaged journal): recover state, never resume. */
                C.have_order = 1;
                memset(&C.order, 0, sizeof(C.order));
                snprintf(C.order.order_id, sizeof(C.order.order_id), "%s", J.open_order ? J.order_id : "UNKNOWN");
                C.res.order_hash = J.open_order ? J.order_hash : 0;
                C.begun = J.open_order;
                C.post_restart = 1;
                char why[120];
                snprintf(why, sizeof(why), "restart: journal %s order %s last state %s", J.chain_ok ? "has open" : "DAMAGED,",
                         C.order.order_id, J.open_order ? J.last_state : "?");
                event("restart_detected", "journal_records=%" PRIu64 " chain_ok=%d bad_at=%" PRIu64 " open_order=%d order_hash=0x%016" PRIx64,
                      J.n_records, J.chain_ok, J.bad_at, J.open_order, J.order_hash);
                go(TD_ST_FAULT, why);
                break;
            }
            go(TD_ST_HOMING, "self-test ok");
        }
        else if (now - C.state_entry_ns > 10000 * MS) go(TD_ST_FAULT, "self-test failed: devices/services unavailable");
        break;
    }
    case TD_ST_HOMING:
        /* No motion without an order permit: homing = verify the arm reports HOME with an empty syringe. */
        if (C.arm.station == TD_STN_HOME && !C.arm.moving && C.arm.syringe_ul == 0) go(TD_ST_IDLE, "arm at home, syringe empty");
        else go(TD_ST_FAULT, "arm not at home or syringe not empty: manual homing required");
        break;
    case TD_ST_IDLE:
        /* A new preparation starts only from a known physical state: arm home, syringe empty. */
        if (!(C.arm_ok && C.arm.station == TD_STN_HOME && C.arm.syringe_ul == 0 && !C.arm.moving)) {
            if (!C.idle_blocked_logged) {
                event("idle_blocked", "station=%u syringe_ul=%d: remove syringe and home the arm before the next order", C.arm.station, C.arm.syringe_ul);
                C.idle_blocked_logged = 1;
            }
            break;
        }
        C.idle_blocked_logged = 0;
        if (now >= C.next_poll_ns) {
            C.next_poll_ns = now + 100 * MS;
            if (conn(&C.rules, TD_RULES_NAME) == -1) break;
            td_simple_req_t req;
            static td_next_order_rep_t rep;
            td_hdr_init(&req.hdr, TD_MSG_NEXT_ORDER, sizeof(req), ++C.seq);
            uint64_t t0 = td_now_ns();
            int rr = td_send(C.rules, &req, sizeof(req), &rep, sizeof(rep), 15 * MS);
            slow_call("rules:next_order", t0);
            if (rr == 0 && rep.has_order) {
                C.have_order = 1;
                C.order = rep.order;
                C.res = rep.result;
                C.recon_ul = rep.recon_volume_ul;
                C.vial_mg = rep.vial_strength_mg;
                snprintf(C.lib_version, sizeof(C.lib_version), "%.31s", rep.library_version);
                memset(&C.permit, 0, sizeof(C.permit));
                go(TD_ST_ORDER_PENDING, "order received");
            }
        }
        break;
    case TD_ST_ORDER_PENDING:
        go(TD_ST_PHARMACIST_REVIEW, "order queued");
        break;
    case TD_ST_PHARMACIST_REVIEW:
        event("approval", "approved_by=\"%s\"", C.order.approved_by[0] ? C.order.approved_by : "(none)");
        go(TD_ST_RULE_CHECK, "approval recorded");
        break;
    case TD_ST_RULE_CHECK:
        if (C.res.verdict != TD_VERDICT_PASS) {
            for (unsigned i = 0; i < C.res.n_findings; i++)
                event("rule_fail", "rule=%s ref=%s msg=\"%s\"", C.res.findings[i].rule_id, C.res.findings[i].ref, C.res.findings[i].msg);
            go(TD_ST_IDLE, "ORDER REJECTED by rule engine: no motion");
            C.have_order = 0;
        } else if (C.order.dose_mg != C.vial_mg || C.order.route != TD_ROUTE_IV) {
            /* Execution capability, not a clinical rule: the simulated cell reconstitutes and draws one whole
             * vial and dilutes it for IV. Anything else is refused before any motion. */
            event("not_prepared", "dose_mg=%d vial_mg=%d route=%s reason=\"partial-vial and IM preparations not modelled by the simulated cell\"",
                  C.order.dose_mg, C.vial_mg, td_route_str(C.order.route));
            abandon_order();
            go(TD_ST_IDLE, "NOT PREPARED: only whole-vial IV preparations are modelled; no motion");
        } else {
            go(TD_ST_VERIFY_KIT, "rule engine PASS");
        }
        break;
    case TD_ST_VERIFY_KIT: {
        if (C.begin_ticket) {
            /* armed; wait (without blocking the loop) until "begin" is on disk */
            int failed;
            if (jdurable(&failed) >= C.begin_ticket) {
                event("journal_durable", "begin_ticket=%" PRIu64 " wait_ms=%" PRIu64, C.begin_ticket, (now - C.begin_wait_ns) / MS);
                C.begin_ticket = 0;
                C.begun = 1;
                go(TD_ST_RECONSTITUTE, "interlock ARMED; order journaled (durable)");
            } else if (failed || now - C.begin_wait_ns > 2000 * MS) {
                C.begin_ticket = 0;
                abandon_order();
                go(TD_ST_INHIBITED, "journal not durable within 2 s: no motion without a durable record");
            }
            break;
        }
        td_ilk_rep_t rep;
        uint64_t h = C.res.order_hash;
        int r = send_ilk(TD_MSG_ARM_REQUEST, &h, sizeof(h), &rep, sizeof(td_order_hash_req_t));
        if (r == 0 && rep.status == EOK && rep.ilk_state == TD_ILK_ARMED) {
            C.permit.order_hash = rep.order_hash;
            C.permit.permit_seq = rep.permit_seq;
            event("armed", "permit_seq=%u", rep.permit_seq);
            /* The order must be durably journaled BEFORE the first motion. */
            if (jpush_t(&C.begin_ticket, "ev=begin order=%s hash=0x%016" PRIx64 " permit_seq=%u product=%s diluent=%s dose_mg=%d final_volume_ul=%d",
                                  C.order.order_id, C.res.order_hash, rep.permit_seq, C.order.product_id, C.order.diluent_id,
                                  C.order.dose_mg, C.order.final_volume_ul) == -1) {
                char why[96];
                snprintf(why, sizeof(why), "journal write failed (%s): no motion without a durable record", strerror(errno));
                abandon_order();
                go(TD_ST_INHIBITED, why);
                break;
            }
            C.begin_wait_ns = now;      /* next ticks: wait for durability, then RECONSTITUTE */
        } else {
            char rs[160];
            uint32_t reasons = r == 0 ? rep.reasons : 0;
            int hard = reasons & (TD_ILK_R_KIT | TD_ILK_R_NO_RULE_PASS | TD_ILK_R_TRIPPED);
            if (hard || now - C.state_entry_ns > ARM_RETRY_NS) {
                char why[200];
                snprintf(why, sizeof(why), "interlock refused: %s (%s)", r == 0 ? td_ilk_reason_str(reasons, rs, sizeof(rs)) : "unreachable",
                         r == 0 ? rep.detail : strerror(errno));
                go(TD_ST_INHIBITED, why);
            }
        }
        break;
    }
    case TD_ST_RECONSTITUTE:
        switch (C.step) {
        case 0: motion_step(1, TD_STN_SCALE, 0, now); C.w_n = 0; break;  /* empty syringe to the scale */
        case 1: {                                                        /* tare: own reading + interlock's own */
            int64_t m;
            if (weigh_stable(now, &m) != 1) break;
            C.tare_ug = m;
            td_order_hash_req_t treq;
            td_tare_rep_t trep;
            td_hdr_init(&treq.hdr, TD_MSG_RECORD_TARE, sizeof(treq), ++C.seq);
            treq.order_hash = C.res.order_hash;
            if (conn(&C.ilk, TD_ILK_NAME) == -1 || td_send(C.ilk, &treq, sizeof(treq), &trep, sizeof(trep), 30 * MS) != 0 || trep.status != EOK) {
                char why[96];
                snprintf(why, sizeof(why), "interlock refused tare: %.60s", trep.detail);
                enter_safe_stop(why);
                break;
            }
            event("tare", "ctrl_tare_ug=%" PRId64 " ilk_tare_ug=%" PRId64 " origin=simulated", m, trep.tare_ug);
            jpush("ev=tare order=%s ctrl_tare_ug=%" PRId64 " ilk_tare_ug=%" PRId64, C.order.order_id, m, trep.tare_ug);
            C.step++; C.step_start_ns = now;
            break;
        }
        case 2: motion_step(1, TD_STN_DILUENT, 0, now); break;
        case 3: motion_step(0, 0, C.recon_ul, now); break;              /* draw reconstitution volume */
        case 4: motion_step(1, TD_STN_DRUG, 0, now); break;
        case 5: motion_step(0, 0, -C.recon_ul, now); break;             /* inject into powder vial */
        case 6: motion_step(0, 0, C.recon_ul, now); break;              /* withdraw entire contents */
        default: go(TD_ST_DRAW, "reconstituted"); break;
        }
        break;
    case TD_ST_DRAW:
        switch (C.step) {
        case 0: motion_step(1, TD_STN_DILUENT, 0, now); break;
        case 1: motion_step(0, 0, C.order.final_volume_ul - C.recon_ul, now); break;   /* further dilution */
        default: go(TD_ST_WEIGH, "drawn to final volume"); break;
        }
        break;
    case TD_ST_WEIGH:
        if (C.step == 0) { motion_step(1, TD_STN_SCALE, 0, now); C.w_n = 0; break; }
        {
            int64_t m;
            int r = weigh_stable(now, &m);
            if (r == 1) {
                C.measured_ug = m;
                event("weighed", "gross_ug=%" PRId64 " spread_ug=%" PRId64 " samples=%d origin=simulated", m, C.w_max - C.w_min, C.w_n);
                go(TD_ST_INDEPENDENT_CHECK, "weighed (stable)");
            }
        }
        break;
    case TD_ST_INDEPENDENT_CHECK: {
        if (conn(&C.ilk, TD_ILK_NAME) == -1) { enter_safe_stop("interlock unreachable"); break; }
        td_order_hash_req_t req;
        td_verify_mass_rep_t rep;
        td_hdr_init(&req.hdr, TD_MSG_VERIFY_MASS, sizeof(req), ++C.seq);
        req.order_hash = C.res.order_hash;
        if (td_send(C.ilk, &req, sizeof(req), &rep, sizeof(rep), 30 * MS) == 0 && rep.status == EOK) {
            event("independent_check", "pass=%u expected_ug=%" PRId64 " measured_ug=%" PRId64 " tolerance_ug=%" PRId64,
                  rep.pass, rep.expected_ug, rep.measured_ug, rep.tolerance_ug);
            /* controller's own gravimetric figures (its own tare/gross reads) next to the interlock's */
            td_grav_t cg;
            td_grav_eval(&cg, C.tare_ug, C.measured_ug, C.order.final_volume_ul, TD_GRAV_DENSITY_ASSUMED_UG_PER_UL,
                         rep.tolerance_ppm > 0 ? rep.tolerance_ppm : TD_GRAV_TOLERANCE_PPM_DEFAULT, TD_GRAV_UNCERTAINTY_UG);
            jpush("ev=cert order=%s hash=0x%016" PRIx64 " product=%s vial_mg=%d dose_mg=%d route=%s diluent=%s target_ul=%d approved_by=%s "
                  "rules=PASS library=%s identity=PASS kit_drug=%s kit_diluent=%s ilk_tare_ug=%" PRId64 " ilk_gross_ug=%" PRId64
                  " ilk_net_ug=%" PRId64 " est_volume_nl=%" PRId64 " deviation_ppm=%d tolerance_ppm=%d uncertainty_ug=%" PRId64
                  " density_ug_per_ul=%d density_status=%s ctrl_tare_ug=%" PRId64 " ctrl_gross_ug=%" PRId64 " ctrl_deviation_ppm=%d crosscheck=%s sw=%s",
                  C.order.order_id, C.res.order_hash, C.order.product_id, C.vial_mg, C.order.dose_mg, td_route_str(C.order.route),
                  C.order.diluent_id, C.order.final_volume_ul, C.order.approved_by[0] ? C.order.approved_by : "-",
                  C.lib_version[0] ? C.lib_version : "?", rep.kit_drug[0] ? rep.kit_drug : "-", rep.kit_diluent[0] ? rep.kit_diluent : "-",
                  rep.tare_ug, rep.measured_ug, rep.net_ug, rep.est_volume_nl, rep.deviation_ppm, rep.tolerance_ppm, rep.uncertainty_ug,
                  rep.density_ug_per_ul, TD_GRAV_DENSITY_STATUS, C.tare_ug, C.measured_ug, cg.deviation_ppm, rep.pass ? "PASS" : "FAIL",
                  TD_SW_VERSION);
            if (rep.pass) go(TD_ST_RELEASE_READY, "independent mass cross-check PASS");
            else { arm_stop("mass mismatch"); go(TD_ST_QUARANTINE, "independent mass cross-check FAIL"); }
        } else if (now - C.state_entry_ns > 2000 * MS) {
            enter_safe_stop("independent check unavailable");
        }
        break;
    }
    case TD_ST_RELEASE_READY: {
        td_ilk_rep_t rep;
        uint64_t h = C.res.order_hash;
        send_ilk(TD_MSG_DISARM, &h, sizeof(h), &rep, sizeof(td_order_hash_req_t));
        memset(&C.permit, 0, sizeof(C.permit));
        go(TD_ST_RELEASED, "released (simulation: automatic release after all gates)");
        journal_end("RELEASED");
        break;
    }
    case TD_ST_RELEASED:
        if (now - C.state_entry_ns > 500 * MS) { C.have_order = 0; go(TD_ST_IDLE, "ready for next order"); }
        break;
    case TD_ST_INHIBITED:
    case TD_ST_QUARANTINE:
        if (C.ack_pending) {
            C.ack_pending = 0;
            char why[80];
            snprintf(why, sizeof(why), "operator %s acknowledged", C.ack_operator);
            abandon_order();
            go(TD_ST_IDLE, why);
        }
        break;
    case TD_ST_SAFE_STOP:
    case TD_ST_FAULT:
    case TD_ST_ESTOP:
        if (SM.state == TD_ST_FAULT && C.post_restart) {
            /* Reconciliation itself never moves anything, so it may start without an operator; its result
             * (QUARANTINE) still needs one. */
            C.post_restart = 0;
            if (jpush("ev=recover order=%s last_state=%s physical_station=%u physical_syringe_ul=%d",
                                  C.order.order_id, J.last_state, C.arm.station, C.arm.syringe_ul) == -1)
                td_log("controller", "journal_error", "op=recover errno=%d (%s)", errno, strerror(errno));
            go(TD_ST_RECOVERY_RECONCILIATION, "post-restart reconciliation (automatic, no motion)");
            break;
        }
        if (C.ack_pending) {
            C.ack_pending = 0;
            char why[80];
            snprintf(why, sizeof(why), "operator %s acknowledged; reconciling", C.ack_operator);
            go(TD_ST_RECOVERY_RECONCILIATION, why);
        }
        break;
    case TD_ST_RECOVERY_RECONCILIATION:
        /* Never resume. If anything is in the syringe or the preparation was interrupted, quarantine it. */
        if (!C.arm_ok) break;
        if (C.arm.syringe_ul > 0 || C.have_order) {
            event("reconcile", "journal_last_state=%s physical: station=%u syringe_ul=%d moving=%u interrupted_order=%d -> quarantine",
                  J.open_order ? J.last_state : "-", C.arm.station, C.arm.syringe_ul, C.arm.moving, C.have_order);
            go(TD_ST_QUARANTINE, "preparation state uncertain or partial: quarantined");
        } else {
            go(TD_ST_IDLE, "reconciled: nothing in progress");
        }
        break;
    default:
        break;
    }
}

/* ---------- status/ack server thread ---------- */
static void *server(void *arg)
{
    (void)arg;
    name_attach_t *att = name_attach(NULL, TD_CTRL_NAME, 0);
    if (!att) { perror("controller: name_attach"); return NULL; }
    for (;;) {
        union { td_hdr_t hdr; td_ctrl_ack_req_t ack; uint8_t raw[256]; } msg;
        struct _msg_info info;
        struct _pulse pulse;
        size_t len;
        rcvid_t rcvid = td_server_receive(att->chid, &msg, sizeof(msg), &info, &pulse, &len, "controller");
        if (rcvid <= 0) continue;
        pthread_mutex_lock(&mtx);
        if (msg.hdr.type == TD_MSG_CTRL_STATUS) {
            td_ctrl_status_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            rep.state = SM.state; rep.n_transitions = SM.n_transitions; rep.n_rejected_transitions = SM.n_rejected;
            rep.n_ticks = C.ticks; rep.n_overruns = C.overruns; rep.order_hash = C.have_order ? C.res.order_hash : 0;
            snprintf(rep.order_id, sizeof(rep.order_id), "%s", C.have_order ? C.order.order_id : "");
            snprintf(rep.last_event, sizeof(rep.last_event), "%s", C.last_event);
            rep.period_ns = C.period_ns; rep.max_late_ns = C.max_late_ns; rep.max_exec_ns = C.max_exec_ns;
            memcpy(rep.late_hist, C.late_hist, sizeof(rep.late_hist));
            rep.win_start_ns = C.w_start_ns; rep.win_ticks = C.w_ticks; rep.win_overruns = C.w_overruns;
            rep.win_max_late_ns = C.w_max_late_ns; rep.win_max_exec_ns = C.w_max_exec_ns;
            memcpy(rep.win_late_hist, C.w_hist, sizeof(rep.win_late_hist));
            rep.worst_exec_log_ns = C.worst_log_ns; rep.worst_exec_lock_ns = C.worst_lock_ns;
            rep.worst_exec_state = C.worst_state; rep.n_stat_resets = C.n_resets;
            rep.order_final_volume_ul = C.have_order ? C.order.final_volume_ul : 0; rep.order_dose_mg = C.have_order ? C.order.dose_mg : 0;
            rep.worst_exec_ipc_ns = C.worst_ipc_ns; rep.worst_exec_scale_ns = C.worst_scale_ns; rep.worst_exec_arm_ns = C.worst_arm_ns;
            /* settled 100 ms after the tick (every probe has recorded its stalls by then, and the ring still holds them) */
            rep.worst_exec_stall_ns = worst_stall_now();
            rep.win_stalls = stall_w_count; rep.win_stall_max_ns = stall_w_max_ns;
            rep.stalls = stall_count; rep.stall_max_ns = stall_max_ns; rep.now_ns = td_now_ns();
            pthread_mutex_lock(&JQ.m);
            rep.journal_records = J.n_records; rep.journal_queue_max = JQ.max_depth; rep.journal_errors = JQ.errors;
            pthread_mutex_unlock(&JQ.m);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
        } else if (msg.hdr.type == TD_MSG_CTRL_ACK) {
            td_ack_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            if (!td_sender_is(&info, "tdctl")) { MsgError(rcvid, EPERM); pthread_mutex_unlock(&mtx); continue; }
            msg.ack.operator_id[TD_ID_LEN - 1] = 0;
            /* Only states that wait for an operator accept an ack; an ack sent at any other time is refused,
             * never latched (a stale ack must not silently clear a later safety stop). */
            int ackable = SM.state == TD_ST_INHIBITED || SM.state == TD_ST_QUARANTINE || SM.state == TD_ST_SAFE_STOP ||
                          SM.state == TD_ST_FAULT || SM.state == TD_ST_ESTOP;
            if (!msg.ack.operator_id[0]) rep.status = EINVAL;
            else if (!ackable) {
                rep.status = EBUSY;
                td_log("controller", "ack_refused", "state=%s operator=\"%s\" reason=\"no hold to acknowledge\"", td_state_str(SM.state), msg.ack.operator_id);
            } else { C.ack_pending = 1; snprintf(C.ack_operator, sizeof(C.ack_operator), "%s", msg.ack.operator_id); }
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
        } else if (msg.hdr.type == TD_MSG_CTRL_RESET_STATS) {
            /* starts a new loop-timing WINDOW; the since-start counters are kept (and logged here, so the full
             * history survives in the log). Operator tool only, like ack. */
            td_ack_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            if (!td_sender_is(&info, "tdctl")) { MsgError(rcvid, EPERM); pthread_mutex_unlock(&mtx); continue; }
            msg.ack.operator_id[TD_ID_LEN - 1] = 0;
            if (!msg.ack.operator_id[0]) rep.status = EINVAL;
            else {
                /* Applied by the loop thread at the start of its next tick (<= one period away), so the new window
                 * begins on a tick boundary and never contains a partial tick or this request's own handling. */
                C.reset_req = 1;
                snprintf(C.reset_operator, sizeof(C.reset_operator), "%s", msg.ack.operator_id);
            }
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
        } else {
            MsgError(rcvid, ENOSYS);
        }
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int c;
    while ((c = getopt(argc, argv, "p:P:")) != -1) {
        switch (c) {
        case 'p': C.period_ns = strtoull(optarg, NULL, 0) * MS; break;
        case 'P': C.prio = atoi(optarg); break;
        default: fprintf(stderr, "usage: %s [-p period_ms] [-P fifo_priority]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    td_sm_init(&SM);
    pthread_t st, jw;
    pthread_create(&st, NULL, server, NULL);

    struct sched_param sp = { .sched_priority = C.prio };
    int pr = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    td_log_async();      /* the 20 ms loop must never block on a log-file write (measured 14.8 ms) */
    td_identity_init("controller");
    mkdir(TD_VAR, 0755);
    mkdir(TD_VAR "/journal", 0750);
    if (td_journal_open(&J, TD_JOURNAL_PATH) == -1)
        td_log("controller", "journal_error", "op=open path=%s errno=%d (%s)", TD_JOURNAL_PATH, errno, strerror(errno));
    else
        td_log("controller", "journal_open", "path=%s records=%" PRIu64 " chain_ok=%d bad_at=%" PRIu64 " open_order=%d order=%s last_state=%s",
               TD_JOURNAL_PATH, J.n_records, J.chain_ok, J.bad_at, J.open_order, J.open_order ? J.order_id : "-", J.open_order ? J.last_state : "-");
    {
        /* explicit, NOT inherited: the writer runs below the control loop (SCHED_OTHER, priority 10) */
        pthread_attr_t ja;
        struct sched_param jp = { .sched_priority = 14 };   /* above Zone B (<= 10), below the loop (20) */
        pthread_attr_init(&ja);
        pthread_attr_setinheritsched(&ja, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&ja, SCHED_OTHER);
        pthread_attr_setschedparam(&ja, &jp);
        int jr = pthread_create(&jw, &ja, journal_writer, NULL);
        td_log("controller", "journal_writer", "created=%d policy=SCHED_OTHER priority=10", jr);
    }
    stall_start();
    td_log("controller", "stall_probe", "cpus=%d priority=60 period_ms=1 min_stall_ms=2", stall_ncpu);
    td_log("controller", "start", "period_ms=%" PRIu64 " policy=SCHED_FIFO priority=%d setsched=%d", C.period_ns / MS, C.prio, pr);

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    C.w_start_ns = td_now_ns();
    for (;;) {
        next.tv_nsec += (long)C.period_ns;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        uint64_t deadline = (uint64_t)next.tv_sec * 1000000000ull + (uint64_t)next.tv_nsec;
        uint64_t now = td_now_ns();
        uint64_t log0 = td_log_ns, ipc0 = td_ipc_ns, sc0 = dev_scale_ns, arm0 = dev_arm_ns;
        pthread_mutex_lock(&mtx);
        uint64_t lock_ns = td_now_ns() - now;
        C.ticks++; C.w_ticks++;
        uint64_t late = now > deadline ? now - deadline : 0;
        if (late > C.max_late_ns) C.max_late_ns = late;
        if (late > C.w_max_late_ns) C.w_max_late_ns = late;
        static const uint64_t edges[7] = { 50000, 100000, 250000, 500000, 1000000, 2000000, 5000000 };
        int b = 0;
        while (b < 7 && late >= edges[b]) b++;
        C.late_hist[b]++; C.w_hist[b]++;
        if (C.reset_req) {
            uint64_t ticks = C.w_ticks, ovr = C.w_overruns, ml = C.w_max_late_ns, me = C.w_max_exec_ns, wl = C.worst_log_ns, wk = C.worst_lock_ns;
            uint64_t wi = C.worst_ipc_ns, wa = C.worst_arm_ns, wsc = C.worst_scale_ns, wst = worst_stall_now();
            uint64_t sc = stall_w_count, sm = stall_w_max_ns;
            uint32_t ws = C.worst_state;
            C.reset_req = 0;
            C.w_start_ns = now; C.w_ticks = C.w_overruns = C.w_max_late_ns = C.w_max_exec_ns = 0;
            memset(C.w_hist, 0, sizeof(C.w_hist));
            C.worst_log_ns = C.worst_lock_ns = C.worst_ipc_ns = C.worst_scale_ns = C.worst_arm_ns = 0; C.worst_state = 0; C.n_resets++;
            C.worst_t0_ns = C.worst_t1_ns = C.worst_stall_ns = 0; C.worst_stall_pending = 0;
            stall_w_count = 0; stall_w_max_ns = 0;
            td_log("controller", "loop_stats_reset", "operator=\"%s\" closed_window_ticks=%" PRIu64 " overruns=%" PRIu64
                   " max_late_us=%" PRIu64 " max_exec_us=%" PRIu64 " worst_log_us=%" PRIu64 " worst_lock_us=%" PRIu64
                   " worst_ipc_us=%" PRIu64 " worst_arm_us=%" PRIu64 " worst_scale_us=%" PRIu64 " worst_stall_us=%" PRIu64
                   " guest_stalls=%" PRIu64 " max_stall_us=%" PRIu64 " worst_state=%s",
                   C.reset_operator, ticks, ovr, ml / 1000, me / 1000, wl / 1000, wk / 1000, wi / 1000, wa / 1000, wsc / 1000, wst / 1000,
                   sc, sm / 1000, td_state_str(ws));
        }
        uint32_t st0 = SM.state;
        tick(now);
        uint64_t end = td_now_ns(), exec = end - now;
        if (exec > C.max_exec_ns) C.max_exec_ns = exec;
        if (exec > C.w_max_exec_ns) { C.w_max_exec_ns = exec; C.worst_log_ns = td_log_ns - log0; C.worst_lock_ns = lock_ns; C.worst_state = st0;
                                      C.worst_ipc_ns = td_ipc_ns - ipc0; C.worst_scale_ns = dev_scale_ns - sc0; C.worst_arm_ns = dev_arm_ns - arm0;
                                      C.worst_t0_ns = now; C.worst_t1_ns = end; C.worst_stall_pending = 1; }
        if (C.worst_stall_pending && end > C.worst_t1_ns + 100 * MS) { C.worst_stall_ns = stall_overlap(C.worst_t0_ns, C.worst_t1_ns); C.worst_stall_pending = 0; }
        if (end > deadline + C.period_ns) { C.overruns++; C.w_overruns++; }  /* tick finished after the next deadline */
        pthread_mutex_unlock(&mtx);
    }
}
