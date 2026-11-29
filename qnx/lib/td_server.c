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

#include "td_qnx.h"

void td_log(const char *src, const char *ev, const char *fmt, ...)
{
    va_list ap;
    printf("%s t_ns=%" PRIu64 " ev=%s ", src, td_now_ns(), ev);
    va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    putchar('\n');
    fflush(stdout);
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

int td_sender_is(pid_t pid, const char *names)
{
    char exe[256];
    td_sender_exe(pid, exe, sizeof(exe));
    const char *base = strrchr(exe, '/');
    base = base ? base + 1 : exe;
    if (!*base) return 0;
    size_t bl = strlen(base);
    for (const char *s = names; *s; ) {
        const char *c = strchr(s, ',');
        size_t l = c ? (size_t)(c - s) : strlen(s);
        if (l == bl && !strncmp(s, base, l)) return 1;
        if (!c) break;
        s = c + 1;
    }
    return 0;
}

int td_tick_timer(int chid, uint64_t period_ns)
{
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) return -1;
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, TD_PULSE_TICK, 0);
    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) return -1;
    struct itimerspec its;
    its.it_value.tv_sec = (time_t)(period_ns / 1000000000ull);
    its.it_value.tv_nsec = (long)(period_ns % 1000000000ull);
    its.it_interval = its.it_value;
    if (timer_settime(tid, 0, &its, NULL) == -1) return -1;
    return (int)tid;
}
