/*
 * /dev/arm resource manager: the actuator driver, and the place the permit is ENFORCED.
 *
 * For every MOVE/PLUNGER devctl the driver sends TD_MSG_PERMIT_CHECK to the interlock with a
 * short timeout. Only an explicit "valid" reply lets the command through to the plant.
 * Default deny: no interlock, timeout, malformed reply, or any reason bit => EPERM.
 * Attached with secpol_resmgr_attach() (policy-controlled permissions in Phase E).
 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <secpol/secpol.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_server.h"
#include "td_arm_dev.h"
#include "td_interlock.h"

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;

static struct {
    int      plant, ilk;          /* connections, -1 = not connected */
    uint32_t seq;
    uint64_t ilk_timeout_ns, plant_timeout_ns;
    td_arm_dev_status_t st;
} D = { .plant = -1, .ilk = -1, .ilk_timeout_ns = 20ull * 1000000ull, .plant_timeout_ns = 50ull * 1000000ull };

static int conn(int *coid, const char *name)
{
    if (*coid == -1) *coid = name_open(name, 0);
    return *coid;
}
static void drop_if_gone(int *coid, int err)
{
    if (*coid != -1 && (err == ESRCH || err == EBADF || err == ENOTCONN)) { name_close(*coid); *coid = -1; }
}

/* 0 = permit valid; otherwise reason bits (never 0 on failure). */
static uint32_t permit_check_once(const td_permit_t *p)
{
    if (conn(&D.ilk, TD_ILK_NAME) == -1) return TD_ARM_R_ILK_UNREACHABLE;
    td_permit_req_t req;
    td_ilk_rep_t rep;
    td_hdr_init(&req.hdr, TD_MSG_PERMIT_CHECK, sizeof(req), ++D.seq);
    req.order_hash = p->order_hash;
    req.permit_seq = p->permit_seq;
    req.reserved2 = 0;
    if (td_send(D.ilk, &req, sizeof(req), &rep, sizeof(rep), D.ilk_timeout_ns) == -1) {
        drop_if_gone(&D.ilk, errno);
        return TD_ARM_R_ILK_UNREACHABLE;
    }
    if (rep.status != EOK) return rep.reasons ? rep.reasons : TD_ARM_R_ILK_UNREACHABLE;
    return 0;
}

/* If the interlock was restarted (QNX SLM), our connection points at the dead instance: the send fails with
 * ESRCH/EBADF/ENOTCONN and the connection is dropped. Ask the NEW instance once. A timeout is not retried, and the
 * new instance decides on its own state (a restarted interlock is TRIPPED until an operator reset), so this never
 * turns a refusal into a permit. Found by test ILK-09. */
static uint32_t permit_check(const td_permit_t *p)
{
    int was = D.ilk;
    uint32_t r = permit_check_once(p);
    if (r == TD_ARM_R_ILK_UNREACHABLE && was != -1 && D.ilk == -1) r = permit_check_once(p);
    return r;
}

static int plant_arm(uint32_t op, uint32_t station, int32_t delta, int32_t rate)
{
    if (conn(&D.plant, TD_PLANT_NAME) == -1) return EIO;
    td_arm_cmd_req_t req;
    td_ack_rep_t rep;
    td_hdr_init(&req.hdr, TD_MSG_ARM_CMD, sizeof(req), ++D.seq);
    req.op = op; req.station = station; req.delta_ul = delta; req.rate_ul_s = rate;
    if (td_send(D.plant, &req, sizeof(req), &rep, sizeof(rep), D.plant_timeout_ns) == -1) {
        int e = errno;
        drop_if_gone(&D.plant, e);
        return e ? e : EIO;
    }
    return rep.status;
}

static void refresh_status(void)
{
    D.st.version = TD_ARM_API_VERSION;
    if (conn(&D.plant, TD_PLANT_NAME) == -1) { D.st.plant_error = ENOENT; return; }
    td_simple_req_t req;
    td_arm_status_rep_t rep;
    td_hdr_init(&req.hdr, TD_MSG_ARM_STATUS, sizeof(req), ++D.seq);
    if (td_send(D.plant, &req, sizeof(req), &rep, sizeof(rep), D.plant_timeout_ns) == -1) {
        D.st.plant_error = errno;
        drop_if_gone(&D.plant, errno);
        return;
    }
    D.st.plant_error = 0;
    D.st.station = rep.station; D.st.target_station = rep.target_station; D.st.moving = rep.moving;
    D.st.plunger_active = rep.plunger_active; D.st.syringe_ul = rep.syringe_ul;
    D.st.plunger_remaining_ul = rep.plunger_remaining_ul; D.st.force_mn = rep.force_mn;
    D.st.sash_closed = rep.sash_closed; D.st.plant_motion_cmds = rep.motion_cmds;
}

static int reply_status(resmgr_context_t *ctp, io_devctl_t *msg, int status, uint32_t ret_val, size_t nbytes)
{
    (void)status;
    msg->o.zero = 0; msg->o.zero2 = 0;
    msg->o.ret_val = (int32_t)ret_val;
    msg->o.nbytes = (uint32_t)nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + nbytes);
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    size_t payload = (size_t)ctp->info.srcmsglen > sizeof(msg->i) ? (size_t)ctp->info.srcmsglen - sizeof(msg->i) : 0;
    void *data = _IO_INPUT_PAYLOAD(msg);

    switch (msg->i.dcmd) {
    case TD_DCMD_ARM_MOVE:
    case TD_DCMD_ARM_PLUNGER: {
        int is_move = msg->i.dcmd == TD_DCMD_ARM_MOVE;
        size_t need = is_move ? sizeof(td_arm_move_t) : sizeof(td_arm_plunger_t);
        if (payload < need) { D.st.malformed++; return EBADMSG; }
        td_arm_move_t mv; td_arm_plunger_t pl;
        const td_permit_t *permit;
        if (is_move) { memcpy(&mv, data, sizeof(mv)); permit = &mv.permit; }
        else         { memcpy(&pl, data, sizeof(pl)); permit = &pl.permit; }
        uint16_t ver = is_move ? mv.version : pl.version;
        if (ver != TD_ARM_API_VERSION) { D.st.malformed++; return EPROTO; }

        D.st.motion_cmds_received++;
        uint64_t t0 = td_now_ns();
        uint32_t why = permit_check(permit);
        uint64_t t1 = td_now_ns();
        if (why) {
            D.st.motion_cmds_denied++;
            char rs[160];
            td_log("arm", "deny", "op=%s client_pid=%d order_hash=0x%016" PRIx64 " permit_seq=%u reasons=%s%s",
                   is_move ? "move" : "plunger", ctp->info.pid, permit->order_hash, permit->permit_seq,
                   td_ilk_reason_str(why & ~(uint32_t)TD_ARM_R_ILK_UNREACHABLE, rs, sizeof(rs)),
                   (why & TD_ARM_R_ILK_UNREACHABLE) ? "|ILK_UNREACHABLE" : "");
            return _RESMGR_ERRNO(EPERM);    /* errno-only reply; reasons are in this log line */
        }
        int r = is_move ? plant_arm(TD_ARM_MOVE, mv.station, 0, 0) : plant_arm(TD_ARM_PLUNGER, 0, pl.delta_ul, pl.rate_ul_s);
        uint64_t t2 = td_now_ns();
        if (r == EOK) D.st.motion_cmds_forwarded++;
        td_log("arm", "forward", "op=%s order_hash=0x%016" PRIx64 " permit_seq=%u station=%u delta_ul=%d rate=%d plant_result=%d permit_us=%" PRIu64 " plant_us=%" PRIu64,
               is_move ? "move" : "plunger", permit->order_hash, permit->permit_seq,
               is_move ? mv.station : 0, is_move ? 0 : pl.delta_ul, is_move ? 0 : pl.rate_ul_s, r, (t1 - t0) / 1000, (t2 - t1) / 1000);
        if (r != EOK) return r;
        return reply_status(ctp, msg, EOK, 0, 0);
    }
    case TD_DCMD_ARM_STOP: {
        D.st.stop_cmds++;
        int r = plant_arm(TD_ARM_STOP, 0, 0, 0);
        td_log("arm", "stop", "client_pid=%d plant_result=%d", ctp->info.pid, r);
        if (r != EOK) return r;
        return reply_status(ctp, msg, EOK, 0, 0);
    }
    case TD_DCMD_ARM_STATUS: {
        uint64_t t0 = td_now_ns();
        refresh_status();
        uint64_t d = td_now_ns() - t0;   /* diagnostics: time spent waiting on the plant for one status */
        if (d > 2000000ull) td_log("arm", "slow_status", "plant_ms=%.2f client_pid=%d", d / 1e6, ctp->info.pid);
    }
        memcpy(_IO_OUTPUT_PAYLOAD(msg), &D.st, sizeof(D.st));
        return reply_status(ctp, msg, EOK, 0, sizeof(D.st));
    default:
        return ENOTTY;
    }
}

static int io_rw_reject(resmgr_context_t *ctp, void *msg, RESMGR_OCB_T *ocb)
{
    (void)ctp; (void)msg; (void)ocb;
    return ENOTSUP;          /* only devctl is supported on /dev/arm */
}

int main(int argc, char **argv)
{
    int c;
    while ((c = getopt(argc, argv, "t:")) != -1) {
        switch (c) {
        case 't': D.ilk_timeout_ns = strtoull(optarg, NULL, 0) * 1000000ull; break;
        default: fprintf(stderr, "usage: %s [-t interlock_timeout_ms]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    dispatch_t *dpp = dispatch_create_channel(-1, DISPATCH_FLAG_NOLOCK);
    if (!dpp) { perror("arm: dispatch_create_channel"); return EXIT_FAILURE; }
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    io_funcs.read = (void *)io_rw_reject;
    io_funcs.write = (void *)io_rw_reject;
    iofunc_attr_init(&attr, S_IFCHR | 0600, NULL, NULL);

    bool perms_set = false;
    if (secpol_resmgr_attach(NULL, dpp, &rattr, TD_ARM_PATH, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr, &perms_set) == -1) {
        perror("arm: secpol_resmgr_attach");
        return EXIT_FAILURE;
    }
    td_log_async();      /* never block a request (and so the 20 ms controller loop) on a log-file write */
    td_identity_init("arm");
    td_log("arm", "start", "path=%s ilk_timeout_ms=%" PRIu64 " secpol_perms_set=%d api_version=%u",
           TD_ARM_PATH, D.ilk_timeout_ns / UINT64_C(1000000), perms_set, TD_ARM_API_VERSION);
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { perror("arm: dispatch_block"); return EXIT_FAILURE; }
        dispatch_handler(ctp);
    }
}
