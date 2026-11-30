/*
 * TrueDraw simulated plant: the physical cell, simulated.
 *
 * Owns the "true" world: arm station, plunger, syringe contents, vials, sash, load cell.
 * Drivers talk to it over QNX message passing exactly as they would talk to hardware;
 * they get measurements (with noise and injected faults), never the truth directly.
 * Motion is integrated lazily from CLOCK_MONOTONIC on every message, so time is real time.
 *
 * Channel: name_attach(NULL, TD_PLANT_NAME, 0). Per the QNX 8.0 docs that channel has
 * _NTO_CHF_UNBLOCK/_DISCONNECT/_COID_DISCONNECT; td_server_receive() handles those pulses.
 *
 * Every physical parameter here is SYNTHETIC (simulation only, not metrology or clinical data).
 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_server.h"

/* SYNTHETIC simulation parameters */
#define MOVE_NS              (300ull * 1000000ull)  /* station-to-station travel time */

/* Simulated SCARA joint model (2 links in the horizontal plane; angles in millidegrees, 0 = +x axis, CCW positive).
 * Link lengths L1 = 260 mm, L2 = 220 mm, base at the origin; station tool positions (x, y mm):
 *   HOME (0, 320)  DILUENT (-230, 250)  DRUG (-110, 330)  SCALE (230, 270)
 * Station joint angles are the inverse kinematics of those points (elbow fixed), computed offline and verified by
 * forward kinematics to 0.01 mm. A move is a point-to-point move in JOINT space with a smoothstep profile over
 * MOVE_NS. These are simulated values (origin "simulated"); console/src/twin/geometry.ts mirrors the constants and
 * tests/host/test_geometry.py checks that the two copies agree. */
#define ARM_L1_MM 260
#define ARM_L2_MM 220
static const int32_t STN_Q_MDEG[4][2] = {
    { 46951, 96828 },   /* HOME    */
    { 92252, 90301 },   /* DILUENT */
    { 69248, 87495 },   /* DRUG    */
    { 11404, 85086 },   /* SCALE   */
};
#define PLUNGER_MAX_RATE     5000                    /* uL/s */
#define SYRINGE_CAPACITY_UL  60000                   /* 60 mL syringe */
#define SYRINGE_TARE_UG      20000000ll              /* 20.000 g empty syringe */
#define DENSITY_UG_PER_UL    1000                    /* 1.000 g/mL "true" fluid density */
#define DILUENT_VIAL_UL      100000                  /* 100 mL diluent container */
#define FORCE_BASE_MN        1000
#define FORCE_STUCK_MN       45000

typedef union {
    uint16_t                    type;
    struct _pulse               pulse;
    td_hdr_t                    hdr;
    td_set_load_req_t           set_load;
    td_set_fault_req_t          set_fault;
    td_arm_cmd_req_t            arm;
    td_load_kit_req_t           kit;
    td_set_sash_req_t           sash;
    td_set_plunger_fault_req_t  pfault;
    uint8_t                     raw[512];
} rx_buf_t;

static struct {
    /* scale */
    int64_t  pan_extra_ug;     /* SET_LOAD: extra mass on the pan (test hook) */
    int32_t  noise_ug;
    uint32_t scale_fault;
    int32_t  drift_ug_per_s;
    uint64_t drift_start_ns;
    uint32_t rng;
    /* arm */
    uint32_t station, target;
    uint64_t move_start_ns, move_end_ns;
    int      moving;
    int32_t  q[2];            /* joint angles (mdeg) when not moving; the hold point if a move was stopped */
    int32_t  q_from[2];       /* joint angles at the start of the current move */
    /* plunger */
    int      plunger_active, plunger_stuck;
    int32_t  plunger_remaining_ul;  /* signed: + draw, - expel */
    int32_t  plunger_rate;
    uint64_t plunger_last_ns;
    int64_t  plunger_frac;          /* sub-uL accumulator (uL * 1e9) */
    int32_t  syringe_ul;
    /* vials */
    int32_t  diluent_vial_ul;
    int32_t  drug_vial_ul;
    char     drug_bc[TD_BARCODE_LEN], diluent_bc[TD_BARCODE_LEN], spare_bc[TD_BARCODE_LEN];
    /* sash, counters */
    int      sash_closed;
    uint32_t motion_cmds, stop_cmds;
} P;

static uint32_t xorshift32(void)
{
    uint32_t x = P.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return P.rng = x;
}

static void reset_world(void)
{
    P.station = P.target = TD_STN_HOME;
    P.moving = 0;
    P.q[0] = P.q_from[0] = STN_Q_MDEG[TD_STN_HOME][0]; P.q[1] = P.q_from[1] = STN_Q_MDEG[TD_STN_HOME][1];
    P.plunger_active = 0;
    P.plunger_remaining_ul = 0;
    P.syringe_ul = 0;
    P.diluent_vial_ul = P.diluent_bc[0] ? DILUENT_VIAL_UL : 0;
    P.drug_vial_ul = 0;
    P.pan_extra_ug = 0;
    P.sash_closed = 1;
    P.motion_cmds = P.stop_cmds = 0;
}

/* Joint angles at 'now': while moving, smoothstep from q_from to the target station's angles. */
static void joints(uint64_t now, int32_t out[2])
{
    if (!P.moving) { out[0] = P.q[0]; out[1] = P.q[1]; return; }
    int64_t f = now <= P.move_start_ns ? 0 : (int64_t)((now - P.move_start_ns) * 1000ull / MOVE_NS);   /* 0..1000 */
    if (f > 1000) f = 1000;
    int64_t s = f * f * (3000 - 2 * f) / 1000000;                                                       /* smoothstep, 0..1000 */
    for (int i = 0; i < 2; i++) out[i] = (int32_t)(P.q_from[i] + (int64_t)(STN_Q_MDEG[P.target][i] - P.q_from[i]) * s / 1000);
}

/* Advance arm and plunger to 'now'. */
static void advance(uint64_t now)
{
    if (P.moving && now >= P.move_end_ns) { P.moving = 0; P.station = P.target; P.q[0] = STN_Q_MDEG[P.target][0]; P.q[1] = STN_Q_MDEG[P.target][1]; }
    if (P.plunger_active) {
        uint64_t dt = now - P.plunger_last_ns;
        P.plunger_last_ns = now;
        if (P.plunger_stuck) return;                       /* no progress; force stays high */
        P.plunger_frac += (int64_t)P.plunger_rate * (int64_t)dt;
        int32_t step = (int32_t)(P.plunger_frac / 1000000000ll);
        P.plunger_frac -= (int64_t)step * 1000000000ll;
        int32_t want = P.plunger_remaining_ul > 0 ? P.plunger_remaining_ul : -P.plunger_remaining_ul;
        if (step > want) step = want;
        if (P.plunger_remaining_ul > 0) {                 /* draw */
            int32_t *src = P.station == TD_STN_DILUENT ? &P.diluent_vial_ul : &P.drug_vial_ul;
            int32_t liquid = step < *src ? step : *src;   /* an empty vial yields air, not liquid */
            *src -= liquid;
            P.syringe_ul += liquid;
            P.plunger_remaining_ul -= step;
        } else {                                          /* expel into the drug vial */
            int32_t liquid = step < P.syringe_ul ? step : P.syringe_ul;
            P.syringe_ul -= liquid;
            P.drug_vial_ul += liquid;
            P.plunger_remaining_ul += step;
        }
        if (P.plunger_remaining_ul == 0) P.plunger_active = 0;
    }
}

static int64_t pan_mass_ug(void)
{
    int64_t m = P.pan_extra_ug;
    if (!P.moving && P.station == TD_STN_SCALE) m += SYRINGE_TARE_UG + (int64_t)P.syringe_ul * DENSITY_UG_PER_UL;
    return m;
}

static int64_t measure(uint64_t now)
{
    int64_t m = pan_mass_ug();
    if (P.noise_ug > 0) m += (int64_t)(xorshift32() % (2u * (uint32_t)P.noise_ug + 1u)) - P.noise_ug;
    if (P.scale_fault == TD_FAULT_DRIFT)
        m += (int64_t)P.drift_ug_per_s * (int64_t)((now - P.drift_start_ns) / 1000000ull) / 1000;
    return m;
}

static int32_t force_mn(void)
{
    if (!P.plunger_active) return 0;
    return P.plunger_stuck ? FORCE_STUCK_MN : FORCE_BASE_MN + P.plunger_rate / 5;
}

static int arm_cmd(const td_arm_cmd_req_t *c, uint64_t now, int from_interlock)
{
    if (c->op == TD_ARM_STOP) {
        P.plunger_active = 0; P.plunger_remaining_ul = 0;
        if (P.moving) {
            joints(now, P.q);                                   /* the arm stops where it is (joint angles hold) ... */
            P.moving = 0; P.station = P.target;                 /* ... but `station` keeps its old simplification: the commanded target */
        }
        P.stop_cmds++;
        return EOK;
    }
    if (from_interlock) return EPERM;                           /* interlock may only stop */
    if (P.moving || P.plunger_active) return EBUSY;
    if (c->op == TD_ARM_MOVE) {
        if (c->station >= TD_STN_COUNT) return EINVAL;
        P.target = c->station;
        P.q_from[0] = P.q[0]; P.q_from[1] = P.q[1];
        P.moving = 1;
        P.move_start_ns = now;
        P.move_end_ns = now + MOVE_NS;
        P.motion_cmds++;
        return EOK;
    }
    if (c->op == TD_ARM_PLUNGER) {
        if (c->delta_ul == 0 || c->rate_ul_s <= 0 || c->rate_ul_s > PLUNGER_MAX_RATE) return EINVAL;
        if (c->delta_ul > 0 && P.station != TD_STN_DILUENT && P.station != TD_STN_DRUG) return EINVAL;
        if (c->delta_ul < 0 && P.station != TD_STN_DRUG) return EINVAL;
        if (c->delta_ul > 0 && P.syringe_ul + c->delta_ul > SYRINGE_CAPACITY_UL) return EINVAL;
        P.plunger_active = 1;
        P.plunger_remaining_ul = c->delta_ul;
        P.plunger_rate = c->rate_ul_s;
        P.plunger_last_ns = now;
        P.plunger_frac = 0;
        P.motion_cmds++;
        return EOK;
    }
    return EINVAL;
}

int main(int argc, char **argv)
{
    int c;
    P.noise_ug = 2000;
    P.rng = 0x5eed1234u;
    while ((c = getopt(argc, argv, "s:n:")) != -1) {
        switch (c) {
        case 's': P.rng = (uint32_t)strtoul(optarg, NULL, 0); if (!P.rng) P.rng = 1; break;
        case 'n': P.noise_ug = atoi(optarg); if (P.noise_ug < 0) P.noise_ug = 0; break;
        default: fprintf(stderr, "usage: %s [-s seed] [-n noise_ug]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    reset_world();

    name_attach_t *att = name_attach(NULL, TD_PLANT_NAME, 0);
    if (att == NULL) { perror("plant: name_attach"); return EXIT_FAILURE; }
    td_log_async();      /* never block a request (and so the 20 ms controller loop) on a log-file write */
    td_identity_init("plant");
    td_log("plant", "start", "name=%s noise_ug=%d ipc_version=%u params=SYNTHETIC", TD_PLANT_NAME, P.noise_ug, TD_IPC_VERSION);

    for (;;) {
        rx_buf_t msg;
        struct _msg_info info;
        struct _pulse pulse;
        size_t len;
        rcvid_t rcvid = td_server_receive(att->chid, &msg, sizeof(msg), &info, &pulse, &len, "plant");
        if (rcvid == -1) { perror("plant: MsgReceive"); break; }
        if (rcvid == 0) continue;

        uint64_t now = td_now_ns();
        uint16_t mtype = msg.hdr.type;
        advance(now);
        /* Simulated operator actions and fault hooks: only the operator tool and the test harness. Everyone
         * else (telemetry, gateway if it ever got a channel) is limited to reads. */
        if (msg.hdr.type == TD_MSG_SET_LOAD || msg.hdr.type == TD_MSG_SET_FAULT || msg.hdr.type == TD_MSG_LOAD_KIT ||
            msg.hdr.type == TD_MSG_SET_SASH || msg.hdr.type == TD_MSG_SET_PLUNGER_FAULT || msg.hdr.type == TD_MSG_PLANT_RESET) {
            if (!td_sender_is(&info, "tdctl,td_test,test_phase_c,test_phase_d,test_phase_e,test_phase_f,test_ai")) {
                char who[160];
                td_log("plant", "identity_reject", "type=0x%x pid=%d sender=\"%s\"", msg.hdr.type, info.pid, td_sender_desc(&info, who, sizeof(who)));
                MsgError(rcvid, EPERM);
                continue;
            }
        }
        td_ack_rep_t ack;
        td_reply_prep(&ack, sizeof(ack), &msg.hdr);

        switch (msg.hdr.type) {
        case TD_MSG_SCALE_READ: {
            if (P.scale_fault == TD_FAULT_DROPOUT) break;   /* no reply: client times out, UNBLOCK pulse frees it */
            td_scale_read_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            rep.mass_ug = measure(now);
            rep.sample_ns = now;
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        case TD_MSG_SET_LOAD:
            P.pan_extra_ug = msg.set_load.load_ug;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "set_load", "load_ug=%" PRId64, P.pan_extra_ug);
            break;
        case TD_MSG_SET_FAULT:
            if (msg.set_fault.fault > TD_FAULT_DRIFT) { MsgError(rcvid, EINVAL); break; }
            P.scale_fault = msg.set_fault.fault;
            P.drift_ug_per_s = msg.set_fault.drift_ug_per_s;
            P.drift_start_ns = now;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "set_fault", "fault=%u drift_ug_per_s=%d", P.scale_fault, P.drift_ug_per_s);
            break;
        case TD_MSG_ARM_CMD: {
            int is_drv = td_sender_is(&info, "arm_resmgr");
            int is_ilk = !is_drv && td_sender_is(&info, "interlock");
            if (!is_drv && !is_ilk) {
                char who[160];
                td_log("plant", "identity_reject", "type=arm_cmd pid=%d sender=\"%s\"", info.pid, td_sender_desc(&info, who, sizeof(who)));
                MsgError(rcvid, EPERM);
                break;
            }
            int r = arm_cmd(&msg.arm, now, is_ilk);
            ack.status = r;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "arm_cmd", "from=%s op=%u station=%u delta_ul=%d rate=%d result=%d motion_cmds=%u",
                   is_drv ? "arm_resmgr" : "interlock", msg.arm.op, msg.arm.station, msg.arm.delta_ul, msg.arm.rate_ul_s,
                   r, P.motion_cmds);
            break;
        }
        case TD_MSG_ARM_STATUS: {
            td_arm_status_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            rep.station = P.station; rep.target_station = P.target; rep.moving = (uint32_t)P.moving;
            rep.plunger_active = (uint32_t)P.plunger_active; rep.plunger_stuck = (uint32_t)P.plunger_stuck;
            rep.syringe_ul = P.syringe_ul; rep.plunger_remaining_ul = P.plunger_remaining_ul;
            rep.force_mn = force_mn(); rep.sash_closed = (uint32_t)P.sash_closed;
            rep.motion_cmds = P.motion_cmds; rep.stop_cmds = P.stop_cmds; rep.t_ns = now;
            { int32_t q[2]; joints(now, q); rep.q1_mdeg = q[0]; rep.q2_mdeg = q[1]; }
            rep.diluent_vial_ul = P.diluent_vial_ul; rep.drug_vial_ul = P.drug_vial_ul;
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        case TD_MSG_KIT_READ: {
            td_kit_rep_t rep;
            td_reply_prep(&rep, sizeof(rep), &msg.hdr);
            memcpy(rep.drug, P.drug_bc, TD_BARCODE_LEN);
            memcpy(rep.diluent, P.diluent_bc, TD_BARCODE_LEN);
            memcpy(rep.spare, P.spare_bc, TD_BARCODE_LEN);
            MsgReply(rcvid, EOK, &rep, sizeof(rep));
            break;
        }
        case TD_MSG_LOAD_KIT:
            memcpy(P.drug_bc, msg.kit.drug, TD_BARCODE_LEN);       P.drug_bc[TD_BARCODE_LEN - 1] = 0;
            memcpy(P.diluent_bc, msg.kit.diluent, TD_BARCODE_LEN); P.diluent_bc[TD_BARCODE_LEN - 1] = 0;
            memcpy(P.spare_bc, msg.kit.spare, TD_BARCODE_LEN); P.spare_bc[TD_BARCODE_LEN - 1] = 0;
            P.diluent_vial_ul = P.diluent_bc[0] ? DILUENT_VIAL_UL : 0;
            P.drug_vial_ul = 0;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "load_kit", "drug=\"%s\" diluent=\"%s\" spare=\"%s\"", P.drug_bc, P.diluent_bc, P.spare_bc);
            break;
        case TD_MSG_SET_SASH:
            P.sash_closed = msg.sash.closed ? 1 : 0;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "sash", "closed=%d", P.sash_closed);
            break;
        case TD_MSG_SET_PLUNGER_FAULT:
            P.plunger_stuck = msg.pfault.stuck ? 1 : 0;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "plunger_fault", "stuck=%d", P.plunger_stuck);
            break;
        case TD_MSG_PLANT_RESET:
            reset_world();
            P.scale_fault = TD_FAULT_NONE;
            P.plunger_stuck = 0;
            MsgReply(rcvid, EOK, &ack, sizeof(ack));
            td_log("plant", "reset", "kit_kept=1");
            break;
        default:
            MsgError(rcvid, ENOSYS);
            break;
        }
        uint64_t d = td_now_ns() - now;   /* diagnostics: a slow reply delays every queued client, incl. the controller */
        if (d > 2000000ull) td_log("plant", "slow_handler", "msg=0x%x ms=%.2f", mtype, d / 1e6);
    }
    name_detach(att, 0);
    return EXIT_FAILURE;
}
