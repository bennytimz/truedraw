/*
 * Phase C on-target test: /dev/scale resource manager + plant IPC contract.
 * Runs ON the QNX target with plant and scale_resmgr already started.
 * Prints one line per check:  PASS|FAIL <id> <description> [detail]
 * and a final line:           RESULT phase_c pass=<n> fail=<m>
 */
#include <errno.h>
#include <stdarg.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_scale_dev.h"

static int npass, nfail;
static uint32_t seq = 1000;

static void check(int ok, const char *id, const char *desc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void check(int ok, const char *id, const char *desc, const char *fmt, ...)
{
    char detail[256] = "";
    va_list ap;
    va_start(ap, fmt); vsnprintf(detail, sizeof(detail), fmt, ap); va_end(ap);
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", id, desc, detail);
    ok ? npass++ : nfail++;
}

static int plant_cmd(int coid, uint16_t type, int64_t load_ug, uint32_t fault, int32_t drift)
{
    td_ack_rep_t rep;
    if (type == TD_MSG_SET_LOAD) {
        td_set_load_req_t r;
        td_hdr_init(&r.hdr, type, sizeof(r), ++seq);
        r.load_ug = load_ug;
        return td_send(coid, &r, sizeof(r), &rep, sizeof(rep), 500000000ull);
    }
    td_set_fault_req_t r;
    td_hdr_init(&r.hdr, type, sizeof(r), ++seq);
    r.fault = fault; r.drift_ug_per_s = drift;
    return td_send(coid, &r, sizeof(r), &rep, sizeof(rep), 500000000ull);
}

static int scale_read(int fd, td_scale_sample_t *s)
{
    memset(s, 0, sizeof(*s));
    return devctl(fd, TD_DCMD_SCALE_READ, s, sizeof(*s), NULL);   /* returns EOK or errno */
}

/* Send raw bytes to the plant (bypassing td_send validation) and return errno (0 = success). */
static int raw_send(int coid, const void *msg, size_t len)
{
    td_scale_read_rep_t rep;
    uint64_t t = 500000000ull;
    TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &t, NULL);
    return MsgSend(coid, msg, len, &rep, sizeof(rep)) == -1 ? errno : 0;
}

int main(void)
{
    td_scale_sample_t s;
    const int64_t noise = 2000;                 /* plant default -n, micrograms */

    int fd = open(TD_SCALE_PATH, O_RDONLY);
    check(fd != -1, "C-01", "open /dev/scale read-only", "errno=%d", fd == -1 ? errno : 0);
    if (fd == -1) goto done;

    int coid = name_open(TD_PLANT_NAME, 0);
    check(coid != -1, "C-02", "name_open plant (fault-injection channel)", "errno=%d", coid == -1 ? errno : 0);
    if (coid == -1) goto done;
    plant_cmd(coid, TD_MSG_SET_FAULT, 0, TD_FAULT_NONE, 0);

    /* --- resource manager behaviour --- */
    int r1 = plant_cmd(coid, TD_MSG_SET_LOAD, 25000000, 0, 0);   /* 25.000 g synthetic load */
    int r2 = scale_read(fd, &s);
    check(r1 == 0 && r2 == EOK && (s.flags == TD_SCALE_F_VALID) && llabs(s.mass_ug - 25000000) <= noise,
          "C-03", "devctl READ returns fresh 25 g sample within noise",
          "set=%d devctl=%d flags=0x%x mass_ug=%" PRId64, r1, r2, s.flags, s.mass_ug);
    check(s.version == TD_SCALE_API_VERSION && s.age_ns < 100000000ull, "C-04", "sample versioned and fresh (<100 ms old)",
          "version=%u age_ns=%" PRIu64, s.version, s.age_ns);

    uint64_t prev_seq = s.seq;
    scale_read(fd, &s);
    check(s.seq == prev_seq + 1, "C-05", "driver sequence number increments", "prev=%" PRIu64 " now=%" PRIu64, prev_seq, s.seq);

    char dummy[8] = {0};
    int r = devctl(fd, __DIOF(_DCMD_MISC, 0x7E, int), dummy, sizeof(int), NULL);
    check(r == ENOTTY, "C-06", "unknown devctl command rejected with ENOTTY", "ret=%d", r);

    errno = 0;
    ssize_t w = write(fd, "x", 1);
    int werr = errno;
    check(w == -1 && (werr == EROFS || werr == EBADF), "C-07", "write() to the load cell rejected",
          "ret=%zd errno=%d (%s)", w, werr, strerror(werr));

    int tfd = open(TD_SCALE_PATH, O_RDONLY);
    char line[256] = {0};
    ssize_t n = tfd == -1 ? -1 : read(tfd, line, sizeof(line) - 1);
    if (tfd != -1) close(tfd);
    if (n > 0 && line[n - 1] == '\n') line[n - 1] = 0;
    check(n > 0 && strstr(line, "flags=VALID") != NULL, "C-08", "read() returns a text sample line", "\"%s\"", line);

    /* --- IPC contract enforcement by the plant (malformed requests) --- */
    td_scale_read_req_t q;
    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q), ++seq); q.hdr.version = 99;
    r = raw_send(coid, &q, sizeof(q));
    check(r == EPROTO, "C-09", "wrong protocol version rejected (EPROTO)", "errno=%d", r);

    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q) + 8, ++seq);
    r = raw_send(coid, &q, sizeof(q));
    check(r == EBADMSG, "C-10", "declared length != bytes sent rejected (EBADMSG)", "errno=%d", r);

    td_hdr_init(&q.hdr, (uint16_t)(TD_MSG_BASE + 0x7F), sizeof(q), ++seq);
    r = raw_send(coid, &q, sizeof(q));
    check(r == ENOSYS, "C-11", "unknown message type rejected (ENOSYS)", "errno=%d", r);

    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q), ++seq); q.hdr.reserved = 1;
    r = raw_send(coid, &q, sizeof(q));
    check(r == EBADMSG, "C-12", "non-zero reserved field rejected (EBADMSG)", "errno=%d", r);

    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q), ++seq);
    r = raw_send(coid, &q, 8);
    check(r == EBADMSG, "C-13", "truncated message rejected (EBADMSG)", "errno=%d", r);

    /* --- timeouts and sensor dropout --- */
    plant_cmd(coid, TD_MSG_SET_FAULT, 0, TD_FAULT_DROPOUT, 0);
    td_scale_read_rep_t rep;
    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q), ++seq);
    uint64_t t0 = td_now_ns();
    int sr = td_send(coid, &q, sizeof(q), &rep, sizeof(rep), 100000000ull);
    int serr = errno;
    uint64_t el = td_now_ns() - t0;
    check(sr == -1 && serr == ETIMEDOUT && el < 1000000000ull, "C-14", "request to unresponsive plant times out (100 ms budget)",
          "errno=%d elapsed_ms=%" PRIu64, sr == -1 ? serr : 0, el / UINT64_C(1000000));

    int64_t last_good = 0;
    scale_read(fd, &s);   /* first failure */
    int stale_ok = (s.flags & TD_SCALE_F_STALE) && !(s.flags & TD_SCALE_F_VALID) && s.last_error == ETIMEDOUT;
    last_good = s.mass_ug;
    uint64_t age1 = s.age_ns;
    check(stale_ok && llabs(last_good - 25000000) <= noise, "C-15", "dropout: sample marked STALE (not VALID), errno ETIMEDOUT",
          "flags=0x%x last_error=%d mass_ug=%" PRId64, s.flags, s.last_error, s.mass_ug);
    scale_read(fd, &s);
    scale_read(fd, &s);
    check((s.flags & TD_SCALE_F_FAULT) && s.consecutive_failures >= TD_SCALE_FAULT_AFTER && s.age_ns > age1,
          "C-16", "dropout: FAULT after 3 consecutive failures; age keeps growing",
          "flags=0x%x fails=%u age_ms=%" PRIu64, s.flags, s.consecutive_failures, s.age_ns / UINT64_C(1000000));

    plant_cmd(coid, TD_MSG_SET_FAULT, 0, TD_FAULT_NONE, 0);
    scale_read(fd, &s);
    check(s.flags == TD_SCALE_F_VALID && s.consecutive_failures == 0, "C-17", "recovery: next read VALID once plant answers",
          "flags=0x%x fails=%u", s.flags, s.consecutive_failures);

    /* --- drift fault (synthetic +1 g/s) --- */
    plant_cmd(coid, TD_MSG_SET_FAULT, 0, TD_FAULT_DRIFT, 1000000);
    usleep(500000);
    scale_read(fd, &s);
    plant_cmd(coid, TD_MSG_SET_FAULT, 0, TD_FAULT_NONE, 0);
    check(s.flags == TD_SCALE_F_VALID && s.mass_ug > 25000000 + 300000, "C-18",
          "drift fault visible in reading (driver alone cannot flag drift)", "mass_ug=%" PRId64, s.mass_ug);

    plant_cmd(coid, TD_MSG_SET_LOAD, 0, 0, 0);
    name_close(coid);
    close(fd);
done:
    printf("RESULT phase_c pass=%d fail=%d\n", npass, nfail);
    return nfail == 0 && npass > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
