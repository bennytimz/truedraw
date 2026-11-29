/*
 * /dev/arm client API (QNX devctl). Served by qnx/drivers/arm/arm_resmgr.
 *
 * Every motion command (MOVE, PLUNGER) carries a permit {order_hash, permit_seq} issued by the
 * safety interlock. The driver validates it WITH THE INTERLOCK on every command (it does not
 * trust the caller). Invalid permit, interlock unreachable or slow => EPERM, and the command
 * never reaches the plant. The denial reasons (TD_ILK_R_*, or ILK_UNREACHABLE) are logged by
 * the driver ("arm ev=deny ... reasons=...") and counted by the interlock.
 * STOP needs no permit: stopping is always allowed.
 */
#ifndef TD_ARM_DEV_H
#define TD_ARM_DEV_H

#include <stdint.h>
#include <devctl.h>

#define TD_ARM_PATH          "/dev/arm"
#define TD_ARM_API_VERSION   1u
#define TD_ARM_R_ILK_UNREACHABLE 0x40000000

typedef struct { uint64_t order_hash; uint32_t permit_seq; uint32_t reserved; } td_permit_t;

typedef struct { uint16_t version; uint16_t reserved; uint32_t station; td_permit_t permit; } td_arm_move_t;
typedef struct { uint16_t version; uint16_t reserved; int32_t delta_ul; int32_t rate_ul_s; uint32_t reserved2; td_permit_t permit; } td_arm_plunger_t;

typedef struct {
    uint16_t version, reserved;
    /* plant arm state (as reported by the plant) */
    uint32_t station, target_station, moving, plunger_active;
    int32_t  syringe_ul, plunger_remaining_ul, force_mn;
    uint32_t sash_closed;
    uint32_t plant_motion_cmds;     /* motion commands the plant actually executed since its reset */
    /* driver counters since driver start */
    uint64_t motion_cmds_received;  /* MOVE/PLUNGER devctls that reached the driver */
    uint64_t motion_cmds_denied;    /* rejected: permit invalid / interlock unreachable */
    uint64_t motion_cmds_forwarded; /* passed to the plant */
    uint64_t stop_cmds;
    uint64_t malformed;
    int32_t  plant_error;           /* errno of last plant status read, 0 = OK */
    uint32_t reserved2;
} td_arm_dev_status_t;

#define TD_DCMD_ARM_MOVE    __DIOT(_DCMD_MISC, 0x10, td_arm_move_t)
#define TD_DCMD_ARM_PLUNGER __DIOT(_DCMD_MISC, 0x11, td_arm_plunger_t)
#define TD_DCMD_ARM_STOP    __DION(_DCMD_MISC, 0x12)
#define TD_DCMD_ARM_STATUS  __DIOF(_DCMD_MISC, 0x13, td_arm_dev_status_t)

#endif
