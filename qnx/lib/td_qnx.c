#include "td_qnx.h"

#include <errno.h>
#include <string.h>
#include <time.h>
#include <sys/neutrino.h>

uint64_t td_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

__thread uint64_t td_ipc_ns;   /* time this thread has spent blocked in td_send (loop diagnostics) */

int td_send(int coid, const void *req, size_t req_len, void *rep, size_t rep_len, uint64_t timeout_ns)
{
    td_hdr_t h;
    if (req_len < sizeof(h) || rep_len < sizeof(td_hdr_t)) { errno = EINVAL; return -1; }
    memcpy(&h, req, sizeof(h));

    uint64_t t = timeout_ns;
    if (TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &t, NULL) == -1)
        return -1;
    memset(rep, 0, rep_len);
    uint64_t t0 = td_now_ns();
    long r = MsgSend(coid, req, req_len, rep, rep_len);
    td_ipc_ns += td_now_ns() - t0;
    if (r == -1) return -1;                       /* errno from kernel/server, e.g. ETIMEDOUT */

    td_err_t e = td_rep_check(rep, rep_len, h.type, h.seq);
    if (e != TD_OK) { errno = td_err_to_errno(e); return -1; }
    return 0;
}
