#include "td_server.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/siginfo.h>
#include <secpol/secpol.h>

#include "td_qnx.h"

__thread uint64_t td_log_ns;   /* time this thread has spent inside td_log() (write to the log file), for loop diagnostics */

/* Asynchronous logging for real-time processes. A write() to the log file can block for many milliseconds (measured:
 * 14.8 ms in one 20 ms controller tick), so after td_log_async() a caller only formats the line (time-stamped when
 * the event happened) into a bounded queue; a SCHED_OTHER writer thread does the file writes. If the queue is full
 * the line is dropped and counted (the writer reports drops); the log is diagnostics, the journal is the durable
 * record. Without td_log_async() td_log writes synchronously, as before. */
#define TDL_N   256
#define TDL_LEN 512
static struct {
    pthread_mutex_t m;
    pthread_cond_t  cv;
    char     line[TDL_N][TDL_LEN];
    uint64_t head, tail, dropped, reported;
    int      on;
} TDL = { .m = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static void *tdl_writer(void *arg)
{
    (void)arg;
    char line[TDL_LEN];
    for (;;) {
        pthread_mutex_lock(&TDL.m);
        while (TDL.head == TDL.tail && TDL.dropped == TDL.reported) pthread_cond_wait(&TDL.cv, &TDL.m);
        uint64_t drop = TDL.dropped - TDL.reported;
        TDL.reported = TDL.dropped;
        int have = TDL.head != TDL.tail;
        if (have) { memcpy(line, TDL.line[TDL.tail % TDL_N], TDL_LEN); TDL.tail++; }
        pthread_mutex_unlock(&TDL.m);
        if (drop) printf("log t_ns=%" PRIu64 " ev=log_dropped lines=%" PRIu64 " reason=\"queue full\"\n", td_now_ns(), drop);
        if (have) fputs(line, stdout);
        fflush(stdout);
    }
    return NULL;
}

int td_log_async(void)
{
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&a, SCHED_OTHER);
    struct sched_param sp = { .sched_priority = 10 };
    pthread_attr_setschedparam(&a, &sp);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int r = pthread_create(&t, &a, tdl_writer, NULL);
    pthread_attr_destroy(&a);
    if (r == 0) TDL.on = 1;
    return r;
}

void td_log(const char *src, const char *ev, const char *fmt, ...)
{
    uint64_t t0 = td_now_ns();
    va_list ap;
    if (!TDL.on) {
        printf("%s t_ns=%" PRIu64 " ev=%s ", src, t0, ev);
        va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
        putchar('\n');
        fflush(stdout);
    } else {
        char buf[TDL_LEN];
        int n = snprintf(buf, sizeof(buf), "%s t_ns=%" PRIu64 " ev=%s ", src, t0, ev);
        if (n < 0 || n >= (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
        va_start(ap, fmt); int m = vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1, fmt, ap); va_end(ap);
        if (m < 0) m = 0;
        n += m;
        if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
        buf[n] = '\n'; buf[n + 1] = 0;
        pthread_mutex_lock(&TDL.m);
        if (TDL.head - TDL.tail >= TDL_N) TDL.dropped++;
        else { memcpy(TDL.line[TDL.head % TDL_N], buf, (size_t)n + 2); TDL.head++; }
        pthread_cond_signal(&TDL.cv);
        pthread_mutex_unlock(&TDL.m);
    }
    td_log_ns += td_now_ns() - t0;
}

rcvid_t td_server_receive(int chid, void *buf, size_t bufsz, struct _msg_info *info, struct _pulse *pulse,
                          size_t *len, const char *who)
{
    for (;;) {
        rcvid_t rcvid = MsgReceive(chid, buf, bufsz, info);
        if (rcvid == -1) return -1;
        if (rcvid == 0) {
            struct _pulse *p = buf;
            switch (p->code) {
            case _PULSE_CODE_DISCONNECT: ConnectDetach(p->scoid); continue;
            case _PULSE_CODE_UNBLOCK:    MsgError((rcvid_t)p->value.sival_long, ETIMEDOUT); continue;
            default:
                if (p->code < 0) continue;            /* other kernel pulses */
                *pulse = *p;
                return 0;
            }
        }
        uint16_t type;
        memcpy(&type, buf, sizeof(type));
        if (type <= _IO_MAX) { MsgError(rcvid, ENOSYS); continue; }
        size_t received = (size_t)info->srcmsglen;
        td_err_t e = received > bufsz ? TD_E_LENGTH : td_req_check(buf, received);
        if (e != TD_OK) {
            td_log(who, "reject", "type=0x%04x len=%zu pid=%d reason=\"%s\"", type, received, info->pid, td_err_str(e));
            MsgError(rcvid, td_err_to_errno(e));
            continue;
        }
        *len = received;
        return rcvid;
    }
}

void td_reply_prep(void *rep, size_t rep_len, const td_hdr_t *req)
{
    memset(rep, 0, rep_len);
    td_hdr_init((td_hdr_t *)rep, (uint16_t)(req->type | TD_REPLY_BIT), (uint32_t)rep_len, req->seq);
}

const char *td_sender_exe(pid_t pid, char *buf, size_t n)
{
    char path[64];
    buf[0] = 0;
    snprintf(path, sizeof(path), "/proc/%d/exefile", (int)pid);
    int fd = open(path, O_RDONLY);
    if (fd == -1) return buf;
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    if (r <= 0) { buf[0] = 0; return buf; }
    buf[r] = 0;
    size_t l = strnlen(buf, (size_t)r);          /* exefile may carry a trailing NUL/space */
    while (l > 0 && (buf[l - 1] == ' ' || buf[l - 1] == '\n')) buf[--l] = 0;
    return buf;
}

static int g_id_mode = -1;
static const char *td_type_name(uint32_t id);

td_id_mode_t td_identity_init(const char *who)
{
    if (g_id_mode == -1) {
        /* A compiled TrueDraw policy declares td_test_t (and the service types) */
        g_id_mode = secpol_get_type_id(NULL, "td_test_t") != SECPOL_INVALID_TYPE ? TD_ID_SECPOL : TD_ID_EXEFILE;
        uint32_t self = secpol_type_id();
        const char *sn = g_id_mode == TD_ID_SECPOL ? td_type_name(self) : NULL;
        td_log(who, "identity", "mode=%s self_type_id=%u self_type=%s",
               g_id_mode == TD_ID_SECPOL ? "secpol_type" : "exefile(weak,spoofable;no compiled TrueDraw policy)",
               self, sn ? sn : "-");
    }
    return (td_id_mode_t)g_id_mode;
}

td_id_mode_t td_identity_mode(void) { return g_id_mode == TD_ID_SECPOL ? TD_ID_SECPOL : TD_ID_EXEFILE; }

/* Known TrueDraw security types. Compiled policies support name->id lookup (secpol_get_type_id) but on the
 * QNX 8.0 secure image secpol_get_type_name() returned NULL for every id, so ids are compared, never names. */
static const char *const TD_TYPES[] = { "plant", "scale_resmgr", "arm_resmgr", "interlock", "rules", "controller",
                                        "gateway", "tdctl", "td_test" };

/* name -> type id, looked up once per name and cached: secpol_get_type_id() costs about 0.1 ms per call (up to 1.4 ms
 * measured on the QEMU target), and it ran on EVERY message a server received. A loaded policy's ids do not change
 * while the process runs. Only valid lookups are cached, so a type missing at first use is looked up again later. */
static struct { char name[48]; uint32_t id; } type_cache[16];
static int n_type_cache;
static pthread_mutex_t type_cache_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t type_id_of(const char *base, size_t l)
{
    char tn[48];
    if (l + 3 > sizeof(tn)) return SECPOL_INVALID_TYPE;
    memcpy(tn, base, l);
    memcpy(tn + l, "_t", 3);
    uint32_t id = SECPOL_INVALID_TYPE;
    pthread_mutex_lock(&type_cache_mtx);
    for (int i = 0; i < n_type_cache; i++) if (!strcmp(type_cache[i].name, tn)) { id = type_cache[i].id; break; }
    pthread_mutex_unlock(&type_cache_mtx);
    if (id != SECPOL_INVALID_TYPE) return id;
    id = secpol_get_type_id(NULL, tn);
    if (id != SECPOL_INVALID_TYPE) {
        pthread_mutex_lock(&type_cache_mtx);
        if (n_type_cache < (int)(sizeof(type_cache) / sizeof(type_cache[0]))) {
            snprintf(type_cache[n_type_cache].name, sizeof(type_cache[0].name), "%s", tn);
            type_cache[n_type_cache++].id = id;
        }
        pthread_mutex_unlock(&type_cache_mtx);
    }
    return id;
}

static int name_in_list(const char *base, size_t bl, const char *names)
{
    for (const char *s = names; *s; ) {
        const char *c = strchr(s, ',');
        size_t l = c ? (size_t)(c - s) : strlen(s);
        if (l == bl && !strncmp(s, base, l)) return 1;
        if (!c) break;
        s = c + 1;
    }
    return 0;
}

int td_sender_is(const struct _msg_info *info, const char *names)
{
    if (td_identity_init("identity") == TD_ID_SECPOL) {
        /* Kernel-attested: procnto fills type_id from the sender's security type. Fail closed. */
        if (info->type_id == SECPOL_INVALID_TYPE) return 0;
        for (const char *s = names; *s; ) {
            const char *c = strchr(s, ',');
            size_t l = c ? (size_t)(c - s) : strlen(s);
            uint32_t id = type_id_of(s, l);
            if (id != SECPOL_INVALID_TYPE && id == info->type_id) return 1;
            if (!c) break;
            s = c + 1;
        }
        return 0;
    }
    char exe[256];
    td_sender_exe(info->pid, exe, sizeof(exe));
    const char *base = strrchr(exe, '/');
    base = base ? base + 1 : exe;
    if (!*base) return 0;
    return name_in_list(base, strlen(base), names);
}

static const char *td_type_name(uint32_t id)
{
    for (unsigned i = 0; i < sizeof(TD_TYPES) / sizeof(TD_TYPES[0]); i++)
        if (id != SECPOL_INVALID_TYPE && type_id_of(TD_TYPES[i], strlen(TD_TYPES[i])) == id) return TD_TYPES[i];
    return NULL;
}

const char *td_sender_desc(const struct _msg_info *info, char *buf, size_t n)
{
    if (td_identity_mode() == TD_ID_SECPOL) {
        const char *tn = td_type_name(info->type_id);
        snprintf(buf, n, "type=%s%s(type_id=%u)", tn ? tn : "non-TrueDraw", tn ? "_t" : "", info->type_id);
    } else {
        char exe[200];
        snprintf(buf, n, "exe=%s", td_sender_exe(info->pid, exe, sizeof(exe)));
    }
    return buf;
}

int td_tick_timer(int chid, uint64_t period_ns, int prio)
{
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio > 0 ? prio : SIGEV_PULSE_PRIO_INHERIT, TD_PULSE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) return -1;
    struct itimerspec its;
    its.it_value.tv_sec = (time_t)(period_ns / 1000000000ull);
    its.it_value.tv_nsec = (long)(period_ns % 1000000000ull);
    its.it_interval = its.it_value;
    if (timer_settime(tid, 0, &its, NULL) == -1) return -1;
    return (int)tid;
}
