/*
 * /dev/scale client API (QNX devctl). Served by qnx/drivers/scale/scale_resmgr.
 *
 *   int fd = open("/dev/scale", O_RDONLY);
 *   td_scale_sample_t s;
 *   devctl(fd, TD_DCMD_SCALE_READ, &s, sizeof s, NULL);   // one fresh sample
 *   read(fd, buf, n)                                       // same sample as one text line
 *
 * write() is rejected with EROFS; unknown devctl commands with ENOTTY.
 */
#ifndef TD_SCALE_DEV_H
#define TD_SCALE_DEV_H

#include <stdint.h>
#include <devctl.h>

#define TD_SCALE_PATH        "/dev/scale"
#define TD_SCALE_API_VERSION 1u
#define TD_SCALE_FAULT_AFTER 3u    /* consecutive failed reads before TD_SCALE_F_FAULT */

typedef struct {
    uint16_t version;              /* TD_SCALE_API_VERSION */
    uint16_t reserved;
    uint32_t flags;                /* TD_SCALE_F_* from td_ipc.h */
    uint64_t seq;                  /* driver read counter (increments every read attempt) */
    int64_t  mass_ug;              /* last good mass, micrograms */
    uint64_t sample_ns;            /* CLOCK_MONOTONIC time of last good sample (0 = none yet) */
    uint64_t age_ns;               /* driver time now - sample_ns, at reply time */
    uint32_t consecutive_failures;
    int32_t  last_error;           /* errno of the last failed plant read, 0 if last read OK */
} td_scale_sample_t;

#define TD_DCMD_SCALE_READ  __DIOF(_DCMD_MISC, 0x01, td_scale_sample_t)

#endif
