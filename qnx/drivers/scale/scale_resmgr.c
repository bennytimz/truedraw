/*
 * /dev/scale resource manager (TrueDraw Phase C).
 *
 * The load-cell driver. On every client read it samples the (simulated) hardware by
 * sending TD_MSG_SCALE_READ to the plant with a hard timeout, validates the reply against
 * the IPC contract, and reports the sample together with its freshness:
 *   VALID  - this read got a fresh sample in time
 *   STALE  - this read failed; the value shown is the last good sample (age grows)
 *   FAULT  - TD_SCALE_FAULT_AFTER or more consecutive failures
 * Consumers (controller, interlock) must treat STALE/FAULT as "no data", never as a value.
 *
 * Attached with secpol_resmgr_attach() so a QNX security policy can set the path's
 * ownership/permissions; with no policy loaded it behaves like resmgr_attach().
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
#include "td_scale_dev.h"
#include "td_server.h"

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;

static struct {
    int      coid;              /* connection to the plant, -1 if not connected */
    uint32_t ipc_seq;
    uint64_t timeout_ns;
    td_scale_sample_t s;        /* latest state reported to clients */
} D = { .coid = -1, .timeout_ns = 50ull * 1000000ull };

static void sample_once(void)
{
    D.s.seq++;
    D.s.version = TD_SCALE_API_VERSION;

    if (D.coid == -1) D.coid = name_open(TD_PLANT_NAME, 0);

    int err = 0;
    if (D.coid == -1) {
        err = errno ? errno : ENOENT;
    } else {
        td_scale_read_req_t req;
        td_scale_read_rep_t rep;
        td_hdr_init(&req.hdr, TD_MSG_SCALE_READ, sizeof(req), ++D.ipc_seq);
        if (td_send(D.coid, &req, sizeof(req), &rep, sizeof(rep), D.timeout_ns) == 0 && rep.status == 0) {
            D.s.mass_ug = rep.mass_ug;
            D.s.sample_ns = rep.sample_ns;
            D.s.consecutive_failures = 0;
            D.s.last_error = 0;
        } else {
            err = errno ? errno : EIO;
            if (err == ESRCH || err == EBADF || err == ENOTCONN) {   /* plant gone: reconnect next time */
                name_close(D.coid);
                D.coid = -1;
            }
        }
    }

    uint64_t now = td_now_ns();
    if (err == 0) {
        D.s.flags = TD_SCALE_F_VALID;
    } else {
        D.s.consecutive_failures++;
        D.s.last_error = err;
        D.s.flags = TD_SCALE_F_STALE;
        if (D.s.consecutive_failures >= TD_SCALE_FAULT_AFTER) D.s.flags |= TD_SCALE_F_FAULT;
        td_log("scale", "read_fail", "seq=%" PRIu64 " errno=%d (%s) consecutive=%u", D.s.seq, err, strerror(err), D.s.consecutive_failures);
    }
    D.s.age_ns = D.s.sample_ns ? now - D.s.sample_ns : 0;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    switch (msg->i.dcmd) {
    case TD_DCMD_SCALE_READ: {
        sample_once();
        memset(&msg->o, 0, sizeof(msg->o));
        memcpy(_IO_OUTPUT_PAYLOAD(msg), &D.s, sizeof(D.s));
        msg->o.nbytes = sizeof(D.s);
        return _RESMGR_PTR(ctp, &msg->o, sizeof(msg->o) + sizeof(D.s));
    }
    default:
        return ENOTTY;   /* QNX 8.0 devctl(): "ENOTTY - the device doesn't support the dcmd command" */
    }
}

/* read(): one text line per open, then EOF, so `cat /dev/scale` prints one sample. */
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->offset > 0) { _IO_SET_READ_NBYTES(ctp, 0); return _RESMGR_NPARTS(0); }

    sample_once();
    char line[200];
    int n = snprintf(line, sizeof(line),
                     "seq=%" PRIu64 " mass_ug=%" PRId64 " age_ns=%" PRIu64 " flags=%s%s%s fails=%u errno=%d\n",
                     D.s.seq, D.s.mass_ug, D.s.age_ns,
                     (D.s.flags & TD_SCALE_F_VALID) ? "VALID" : "",
                     (D.s.flags & TD_SCALE_F_STALE) ? "STALE" : "",
                     (D.s.flags & TD_SCALE_F_FAULT) ? "|FAULT" : "",
                     D.s.consecutive_failures, D.s.last_error);
    size_t len = (size_t)n < msg->i.nbytes ? (size_t)n : msg->i.nbytes;
    ocb->offset += (off_t)len;
    _IO_SET_READ_NBYTES(ctp, len);
    SETIOV(ctp->iov, line, len);
    return _RESMGR_NPARTS(1);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    (void)ctp; (void)msg; (void)ocb;
    return EROFS;    /* a load cell is an input device */
}

int main(int argc, char **argv)
{
    int c;
    while ((c = getopt(argc, argv, "t:")) != -1) {
        switch (c) {
        case 't': D.timeout_ns = strtoull(optarg, NULL, 0) * 1000000ull; break;
        default:
            fprintf(stderr, "usage: %s [-t plant_timeout_ms]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    td_log_async();      /* never block a read (and so the controller and interlock) on a log-file write */
    dispatch_t *dpp = dispatch_create_channel(-1, DISPATCH_FLAG_NOLOCK);
    if (dpp == NULL) { perror("scale: dispatch_create_channel"); return EXIT_FAILURE; }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.devctl = io_devctl;
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    iofunc_attr_init(&attr, S_IFCHR | 0444, NULL, NULL);

    bool perms_set = false;
    int id = secpol_resmgr_attach(NULL, dpp, &rattr, TD_SCALE_PATH, _FTYPE_ANY, 0,
                                  &connect_funcs, &io_funcs, &attr, &perms_set);
    if (id == -1) { perror("scale: secpol_resmgr_attach"); return EXIT_FAILURE; }
    td_log("scale", "start", "path=%s timeout_ms=%" PRIu64 " secpol_perms_set=%d api_version=%u",
           TD_SCALE_PATH, D.timeout_ns / UINT64_C(1000000), perms_set, TD_SCALE_API_VERSION);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) { perror("scale: dispatch_context_alloc"); return EXIT_FAILURE; }
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) { perror("scale: dispatch_block"); return EXIT_FAILURE; }
        dispatch_handler(ctp);
    }
}
