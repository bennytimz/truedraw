#include "td_server.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/siginfo.h>
#include <secpol/secpol.h>

#include "td_qnx.h"

__thread uint64_t td_log_ns;   /* time this thread has spent inside td_log() (write to the log file), for loop diagnostics */

void td_log(const char *src, const char *ev, const char *fmt, ...)
{
    uint64_t t0 = td_now_ns();
    va_list ap;
    printf("%s t_ns=%" PRIu64 " ev=%s ", src, td_now_ns(), ev);
    va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    putchar('\n');
    fflush(stdout);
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

static uint32_t type_id_of(const char *base, size_t l)
{
    char tn[48];
    if (l + 3 > sizeof(tn)) return SECPOL_INVALID_TYPE;
    memcpy(tn, base, l);
    memcpy(tn + l, "_t", 3);
    return secpol_get_type_id(NULL, tn);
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
