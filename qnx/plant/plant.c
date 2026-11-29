/*
 * TrueDraw simulated plant (Phase C: load cell only).
 *
 * The plant stands in for the physical cell. It owns the "true" state of the world and
 * answers hardware-level requests from drivers over QNX message passing. Drivers never
 * see the true value directly: they get a measured value with noise and injected faults.
 *
 * Channel: name_attach(NULL, TD_PLANT_NAME, 0) -> /dev/name/local/truedraw_plant.
 * Per the QNX 8.0 name_attach() docs that channel has _NTO_CHF_UNBLOCK, _NTO_CHF_DISCONNECT
 * and _NTO_CHF_COID_DISCONNECT set, so we handle the corresponding pulses.
 *
 * All numbers here are synthetic simulation parameters, not clinical or metrological values.
 */
#include <errno.h>
#include <stdarg.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"

typedef union {
    uint16_t            type;
    struct _pulse       pulse;
    td_hdr_t            hdr;
    td_scale_read_req_t scale_read;
    td_set_load_req_t   set_load;
    td_set_fault_req_t  set_fault;
    uint8_t             raw[256];
} rx_buf_t;

static struct {
    int64_t  load_ug;          /* true mass on the pan */
    int32_t  noise_ug;         /* +/- uniform noise amplitude */
    uint32_t fault;            /* td_scale_fault_t */
    int32_t  drift_ug_per_s;
    uint64_t drift_start_ns;
    uint32_t rng;              /* xorshift32 state: deterministic, seedable */
} P = { .noise_ug = 2000, .rng = 0x5eed1234u };

static uint32_t xorshift32(void)
{
    uint32_t x = P.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return P.rng = x;
}

static int64_t measure(uint64_t now)
{
    int64_t m = P.load_ug;
    if (P.noise_ug > 0)
        m += (int64_t)(xorshift32() % (2u * (uint32_t)P.noise_ug + 1u)) - P.noise_ug;
    if (P.fault == TD_FAULT_DRIFT)
        m += (int64_t)P.drift_ug_per_s * (int64_t)((now - P.drift_start_ns) / 1000000ull) / 1000;
    return m;
}

static void log_ev(const char *ev, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void log_ev(const char *ev, const char *fmt, ...)
{
    va_list ap;
    printf("plant t_ns=%" PRIu64 " ev=%s ", td_now_ns(), ev);
    va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    putchar('\n');
    fflush(stdout);
}

int main(int argc, char **argv)
{
    int c;
    while ((c = getopt(argc, argv, "s:n:")) != -1) {
        switch (c) {
        case 's': P.rng = (uint32_t)strtoul(optarg, NULL, 0); if (!P.rng) P.rng = 1; break;
        case 'n': P.noise_ug = atoi(optarg); if (P.noise_ug < 0) P.noise_ug = 0; break;
        default:
            fprintf(stderr, "usage: %s [-s seed] [-n noise_ug]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    name_attach_t *att = name_attach(NULL, TD_PLANT_NAME, 0);
    if (att == NULL) { perror("plant: name_attach"); return EXIT_FAILURE; }
    log_ev("start", "name=%s chid=%d noise_ug=%d ipc_version=%u", TD_PLANT_NAME, att->chid, P.noise_ug, TD_IPC_VERSION);

    for (;;) {
        rx_buf_t msg;
        struct _msg_info info;
        rcvid_t rcvid = MsgReceive(att->chid, &msg, sizeof(msg), &info);
        if (rcvid == -1) { perror("plant: MsgReceive"); break; }

        if (rcvid == 0) {                                   /* pulse */
            switch (msg.pulse.code) {
            case _PULSE_CODE_DISCONNECT:
                ConnectDetach(msg.pulse.scoid);
                break;
            case _PULSE_CODE_UNBLOCK:
                /* A REPLY-blocked client timed out (or was signalled). Let it go. */
                MsgError((rcvid_t)msg.pulse.value.sival_long, ETIMEDOUT);
                log_ev("unblock", "rcvid=%ld", msg.pulse.value.sival_long);
                break;
            default:
                break;
            }
            continue;
        }

        if (msg.type <= _IO_MAX) { MsgError(rcvid, ENOSYS); continue; }   /* QNX system msg */

        size_t received = (size_t)info.srcmsglen;
        td_err_t e = (received > sizeof(msg)) ? TD_E_LENGTH : td_req_check(&msg, received);
        if (e != TD_OK) {
            log_ev("reject", "type=0x%04x len=%zu reason=\"%s\"", msg.type, received, td_err_str(e));
            MsgError(rcvid, td_err_to_errno(e));
            continue;
        }

        uint64_t now = td_now_ns();
        switch (msg.hdr.type) {
        case TD_MSG_SCALE_READ: {
            if (P.fault == TD_FAULT_DROPOUT)
                break;  /* no reply: the client's timeout fires, we answer its UNBLOCK pulse */
            td_scale_read_rep_t rep;
            memset(&rep, 0, sizeof(rep));
            td_hdr_init(&rep.hdr, TD_MSG_SCALE_READ | TD_REPLY_BIT, sizeof(rep), msg.hdr.seq);
            rep.mass_ug = measure(now);
            rep.sample_ns = now;
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        case TD_MSG_SET_LOAD: {
            P.load_ug = msg.set_load.load_ug;
            td_ack_rep_t rep = {0};
            td_hdr_init(&rep.hdr, TD_MSG_SET_LOAD | TD_REPLY_BIT, sizeof(rep), msg.hdr.seq);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            log_ev("set_load", "load_ug=%" PRId64, P.load_ug);
            break;
        }
        case TD_MSG_SET_FAULT: {
            td_ack_rep_t rep = {0};
            td_hdr_init(&rep.hdr, TD_MSG_SET_FAULT | TD_REPLY_BIT, sizeof(rep), msg.hdr.seq);
            if (msg.set_fault.fault > TD_FAULT_DRIFT) {
                MsgError(rcvid, EINVAL);
                log_ev("reject", "type=set_fault reason=\"unknown fault %u\"", msg.set_fault.fault);
                break;
            }
            P.fault = msg.set_fault.fault;
            P.drift_ug_per_s = msg.set_fault.drift_ug_per_s;
            P.drift_start_ns = now;
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            log_ev("set_fault", "fault=%u drift_ug_per_s=%d", P.fault, P.drift_ug_per_s);
            break;
        }
        }
    }
    name_detach(att, 0);
    return EXIT_FAILURE;
}
