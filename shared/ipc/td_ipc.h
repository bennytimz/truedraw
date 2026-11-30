/*
 * TrueDraw IPC contract, version 1.
 *
 * Portable C (no QNX headers) so the validation logic is unit-tested on the host and
 * compiled unchanged for QNX 8.0. Every message starts with td_hdr_t, whose first
 * field is a 16-bit type, following the QNX convention. All TrueDraw types are above
 * _IO_MAX (0x1FF) so they can never be confused with QNX system/resource-manager messages.
 *
 * Rules (enforced by td_req_check / td_rep_check):
 *   - version must equal TD_IPC_VERSION
 *   - length must equal the exact struct size for the type AND match bytes received
 *   - reserved fields must be zero
 *   - a reply must carry the request type | TD_REPLY_BIT and echo the request seq
 *   - every request is sent with a timeout; no timeout = no request (see qnx/lib/td_qnx.h)
 */
#ifndef TD_IPC_H
#define TD_IPC_H

#include <stddef.h>
#include <stdint.h>
#include "td_order.h"
#include "td_rules.h"

#define TD_IPC_VERSION   1u
#define TD_MSG_BASE      0x1000u   /* > _IO_MAX (0x1FF) */
#define TD_REPLY_BIT     0x8000u

/* Names registered with name_attach(): /dev/name/local/<name> */
/* Install layout (baked into the image by qnx/image/build-image.sh): read-only programs and data in
 * TD_HOME (system partition), writable logs in TD_VAR (data partition). */
#define TD_HOME          "/system/truedraw"
#define TD_VAR           "/data/var/truedraw"
#define TD_PLANT_NAME    "truedraw_plant"
#define TD_RULES_NAME    "truedraw_rules"
#define TD_ILK_NAME      "truedraw_interlock"
#define TD_CTRL_NAME     "truedraw_controller"

/* Plunger force limit while the plunger moves: ONE value, used by the controller (-> SAFE_STOP), by the interlock
 * (-> TRIP, independent check on its own plant read), published in telemetry for the console, and documented in
 * docs/clinical/sources.md. ENGINEERING threshold for the simulated stuck-plunger/occlusion fault, not a clinical value. */
#define TD_PLUNGER_FORCE_LIMIT_MN 20000

typedef enum {
    TD_MSG_SCALE_READ = TD_MSG_BASE + 0x01, /* scale driver -> plant: sample the load cell   */
    TD_MSG_SET_LOAD   = TD_MSG_BASE + 0x02, /* test/fault hook -> plant: set true pan mass   */
    TD_MSG_SET_FAULT  = TD_MSG_BASE + 0x03, /* test/fault hook -> plant: inject scale fault  */
    /* plant: arm, kit, sash (Phase D) */
    TD_MSG_ARM_CMD    = TD_MSG_BASE + 0x04, /* arm driver (or interlock: STOP only) -> plant   */
    TD_MSG_ARM_STATUS = TD_MSG_BASE + 0x05, /* anyone -> plant: arm/plunger/sash/syringe     */
    TD_MSG_KIT_READ   = TD_MSG_BASE + 0x06, /* interlock -> plant: identity-station barcodes */
    TD_MSG_LOAD_KIT   = TD_MSG_BASE + 0x07, /* operator/test -> plant: put vials in the cell */
    TD_MSG_SET_SASH   = TD_MSG_BASE + 0x08, /* operator/test -> plant: open/close sash       */
    TD_MSG_PLANT_RESET= TD_MSG_BASE + 0x09, /* test -> plant: empty syringe, arm home        */
    TD_MSG_SET_PLUNGER_FAULT = TD_MSG_BASE + 0x0A, /* test -> plant: stuck plunger on/off    */
    /* rule engine */
    TD_MSG_SUBMIT_ORDER = TD_MSG_BASE + 0x20, /* operator tool (tdctl) only -> rules: signed order */
    TD_MSG_NEXT_ORDER   = TD_MSG_BASE + 0x21, /* controller -> rules: pop next evaluated order */
    TD_MSG_SUBMIT_DRAFT = TD_MSG_BASE + 0x22, /* AI gateway only -> rules: UNSIGNED draft; stored for
                                                 pharmacist review, never evaluated or queued   */
    TD_MSG_CHECK_ORDER  = TD_MSG_BASE + 0x23, /* operator tool (tdctl) only -> rules: EVALUATE ONLY. Same request/
                                                 reply as SUBMIT_ORDER; never queued, interlock never notified */
    /* interlock */
    TD_MSG_RULE_RESULT  = TD_MSG_BASE + 0x30, /* rules -> interlock (only the rules process)  */
    TD_MSG_ARM_REQUEST  = TD_MSG_BASE + 0x31, /* controller -> interlock                     */
    TD_MSG_HEARTBEAT    = TD_MSG_BASE + 0x32, /* controller -> interlock                     */
    TD_MSG_PERMIT_CHECK = TD_MSG_BASE + 0x33, /* arm driver -> interlock (only /dev/arm)      */
    TD_MSG_ILK_STATUS   = TD_MSG_BASE + 0x34, /* anyone -> interlock                         */
    TD_MSG_ILK_RESET    = TD_MSG_BASE + 0x35, /* operator tool -> interlock                  */
    TD_MSG_DISARM       = TD_MSG_BASE + 0x36, /* controller -> interlock: preparation ended   */
    TD_MSG_VERIFY_MASS  = TD_MSG_BASE + 0x37, /* controller -> interlock: independent check   */
    TD_MSG_RECORD_TARE  = TD_MSG_BASE + 0x38, /* controller -> interlock: empty syringe is on the scale;
                                                 the interlock checks that ITSELF and reads the tare itself */
    /* controller */
    TD_MSG_CTRL_STATUS  = TD_MSG_BASE + 0x40, /* anyone -> controller                        */
    TD_MSG_CTRL_ACK     = TD_MSG_BASE + 0x41, /* operator tool -> controller: clear INHIBITED/QUARANTINE */
    TD_MSG_CTRL_RESET_STATS = TD_MSG_BASE + 0x42, /* operator tool -> controller: start a new loop-timing window */
} td_msg_type_t;

typedef struct {
    uint16_t type;      /* td_msg_type_t (| TD_REPLY_BIT in replies) */
    uint16_t version;   /* TD_IPC_VERSION */
    uint32_t length;    /* total message size in bytes, header included */
    uint32_t seq;       /* sender's sequence number; replies echo it */
    uint32_t reserved;  /* must be 0 */
} td_hdr_t;

/* Scale fault modes understood by the simulated plant. */
typedef enum {
    TD_FAULT_NONE    = 0,
    TD_FAULT_DROPOUT = 1,   /* plant stops answering scale reads (requests time out) */
    TD_FAULT_DRIFT   = 2,   /* reading drifts by drift_ug_per_s */
} td_scale_fault_t;

/* Flags in a scale sample. */
#define TD_SCALE_F_VALID   0x0001u  /* sample came from the plant within the deadline     */
#define TD_SCALE_F_STALE   0x0002u  /* latest read failed; value is the last good sample  */
#define TD_SCALE_F_FAULT   0x0004u  /* driver has seen >= TD_SCALE_FAULT_AFTER failures   */

typedef struct { td_hdr_t hdr; } td_scale_read_req_t;

typedef struct {
    td_hdr_t hdr;
    int32_t  status;      /* 0 = OK, else errno-style code */
    uint32_t reserved2;
    int64_t  mass_ug;     /* measured mass, micrograms (integer: no floats on the wire) */
    uint64_t sample_ns;   /* plant CLOCK_MONOTONIC time of the sample */
} td_scale_read_rep_t;

typedef struct { td_hdr_t hdr; int64_t load_ug; } td_set_load_req_t;

typedef struct {
    td_hdr_t hdr;
    uint32_t fault;           /* td_scale_fault_t */
    int32_t  drift_ug_per_s;  /* only for TD_FAULT_DRIFT */
} td_set_fault_req_t;

typedef struct { td_hdr_t hdr; int32_t status; uint32_t reserved2; } td_ack_rep_t;

/* ---------------- plant: arm, kit, sash ---------------- */
typedef enum { TD_STN_HOME = 0, TD_STN_DILUENT = 1, TD_STN_DRUG = 2, TD_STN_SCALE = 3, TD_STN_COUNT } td_station_t;
typedef enum { TD_ARM_STOP = 0, TD_ARM_MOVE = 1, TD_ARM_PLUNGER = 2 } td_arm_op_t;
#define TD_BARCODE_LEN 48

typedef struct {
    td_hdr_t hdr;
    uint32_t op;            /* td_arm_op_t */
    uint32_t station;       /* MOVE target */
    int32_t  delta_ul;      /* PLUNGER: + draw into syringe, - expel */
    int32_t  rate_ul_s;     /* PLUNGER: > 0 */
} td_arm_cmd_req_t;

typedef struct { td_hdr_t hdr; } td_simple_req_t;     /* header-only requests */

typedef struct {
    td_hdr_t hdr;
    int32_t  status;
    uint32_t station;           /* current station (valid when !moving) */
    uint32_t target_station;
    uint32_t moving;            /* arm travelling */
    uint32_t plunger_active;    /* plunger moving */
    uint32_t plunger_stuck;     /* fault injected (sim truth; drivers must infer from force/progress) */
    int32_t  syringe_ul;        /* fluid in syringe */
    int32_t  plunger_remaining_ul;
    int32_t  force_mn;          /* plunger force, millinewtons */
    uint32_t sash_closed;
    uint32_t motion_cmds;       /* MOVE/PLUNGER commands accepted by the plant since reset */
    uint32_t stop_cmds;
    uint64_t t_ns;
    int32_t  q1_mdeg, q2_mdeg;  /* simulated SCARA joint angles (millidegrees), see qnx/plant/plant.c */
    int32_t  diluent_vial_ul, drug_vial_ul;   /* liquid in the two kit vials (SIM TRUTH: a real cell could not see this) */
} td_arm_status_rep_t;

/* Rack: drug slot, diluent slot (both part of the kit the order uses) and a SPARE slot: a stocked look-alike vial the
 * arm never visits (empty string = slot empty). In the Lidocaine Test the lidocaine and NaCl vials swap places. */
typedef struct { td_hdr_t hdr; int32_t status; uint32_t reserved2; char drug[TD_BARCODE_LEN]; char diluent[TD_BARCODE_LEN]; char spare[TD_BARCODE_LEN]; } td_kit_rep_t;
typedef struct { td_hdr_t hdr; char drug[TD_BARCODE_LEN]; char diluent[TD_BARCODE_LEN]; char spare[TD_BARCODE_LEN]; } td_load_kit_req_t;
typedef struct { td_hdr_t hdr; uint32_t closed; uint32_t reserved2; } td_set_sash_req_t;
typedef struct { td_hdr_t hdr; uint32_t stuck; uint32_t reserved2; } td_set_plunger_fault_req_t;

/* ---------------- rule engine ---------------- */
typedef struct { td_hdr_t hdr; td_order_t order; } td_submit_order_req_t;
typedef struct { td_hdr_t hdr; int32_t status; uint32_t reserved2; td_rule_result_t result; } td_submit_order_rep_t;
/* A draft must have an empty approved_by: the gateway cannot sign. status EOK => stored as draft_no. */
typedef struct { td_hdr_t hdr; td_order_t draft; } td_submit_draft_req_t;
typedef struct { td_hdr_t hdr; int32_t status; uint32_t draft_no; } td_submit_draft_rep_t;
typedef struct {
    td_hdr_t hdr;
    int32_t  status;
    uint32_t has_order;
    int32_t  recon_volume_ul;   /* from the drug library for this product/route (0 = not applicable) */
    int32_t  vial_strength_mg;  /* from the drug library (strength_mg) */
    td_order_t order;
    td_rule_result_t result;
    char     library_version[32];   /* drug-library version the result was computed with */
} td_next_order_rep_t;

/* ---------------- interlock ---------------- */
typedef struct { td_hdr_t hdr; td_order_t order; uint64_t order_hash; uint32_t verdict; uint32_t reserved2; } td_rule_result_req_t;
typedef struct { td_hdr_t hdr; uint64_t order_hash; } td_order_hash_req_t;        /* ARM_REQUEST, DISARM, VERIFY_MASS */
typedef struct { td_hdr_t hdr; uint32_t ctrl_state; uint32_t reserved2; } td_heartbeat_req_t;
typedef struct { td_hdr_t hdr; uint64_t order_hash; uint32_t permit_seq; uint32_t reserved2; } td_permit_req_t;
typedef struct { td_hdr_t hdr; char operator_id[TD_ID_LEN]; } td_ilk_reset_req_t;
typedef struct {
    td_hdr_t hdr;
    int32_t  status;
    uint32_t ilk_state;         /* td_ilk_state_t */
    uint32_t reasons;           /* blockers / trip reasons / permit-denial reasons (TD_ILK_R_*) */
    uint32_t permit_seq;
    uint64_t order_hash;
    uint64_t permit_expiry_ns;
    uint64_t n_arms, n_trips, n_permit_ok, n_permit_denied, n_identity_rejects;
    char     detail[64];
} td_ilk_rep_t;                 /* reply to ARM_REQUEST, HEARTBEAT, PERMIT_CHECK, ILK_STATUS, ILK_RESET, DISARM */
typedef struct {
    td_hdr_t hdr;
    int32_t  status;
    uint32_t pass;
    int64_t  expected_ug, measured_ug, tolerance_ug;   /* expected/measured GROSS (tare + fluid) */
    uint32_t scale_flags;
    uint32_t reserved2;
    /* interlock's own gravimetric evaluation (core/td_grav.c), from its own tare and gross reads */
    int64_t  tare_ug, net_ug, expected_net_ug, est_volume_nl, uncertainty_ug;
    int32_t  deviation_ppm, tolerance_ppm, density_ug_per_ul, reserved3;
    char     kit_drug[TD_BARCODE_LEN], kit_diluent[TD_BARCODE_LEN];   /* interlock's own barcode read */
} td_verify_mass_rep_t;

typedef struct { td_hdr_t hdr; int32_t status; uint32_t scale_flags; int64_t tare_ug; char detail[64]; } td_tare_rep_t;

/* ---------------- controller ---------------- */
typedef struct {
    td_hdr_t hdr;
    int32_t  status;
    uint32_t state;             /* td_state_t */
    uint64_t n_transitions, n_rejected_transitions, n_ticks, n_overruns;
    uint64_t order_hash;
    char     order_id[TD_ID_LEN];
    char     last_event[96];
    /* control-loop timing (since start): wake-up lateness vs the absolute deadline */
    uint64_t period_ns, max_late_ns, max_exec_ns;
    uint64_t late_hist[8];        /* lateness < 50us, <100us, <250us, <500us, <1ms, <2ms, <5ms, >=5ms */
    uint64_t journal_records, journal_queue_max, journal_errors;
    /* the same loop timing for the current WINDOW (since the last operator reset; = since start if never reset).
     * The since-start fields above are never reset. */
    uint64_t win_start_ns, win_ticks, win_overruns, win_max_late_ns, win_max_exec_ns;
    uint64_t win_late_hist[8];
    /* where the slowest tick of the window spent its time: writing the log file, waiting for the state lock */
    uint64_t worst_exec_log_ns, worst_exec_lock_ns;
    uint32_t worst_exec_state, n_stat_resets;
    /* ... and blocked in IPC: interlock/rules messages (td_send), /dev/scale reads, /dev/arm calls */
    uint64_t worst_exec_ipc_ns, worst_exec_scale_ns, worst_exec_arm_ns;
    int32_t  order_final_volume_ul, order_dose_mg;   /* of the order the controller holds (0 = none) */
    /* guest-stall probe (controller, one SCHED_FIFO 60 thread per CPU): a CPU that ran nothing for >= 2 ms was paused
     * by the host. worst_exec_stall_ns = how much of the slowest tick (deadline..end) fell inside such a pause. */
    uint64_t worst_exec_stall_ns, win_stalls, win_stall_max_ns, stalls, stall_max_ns;
    uint64_t now_ns;                                 /* controller clock when this status was built (window age) */
} td_ctrl_status_rep_t;
typedef struct { td_hdr_t hdr; char operator_id[TD_ID_LEN]; } td_ctrl_ack_req_t;

/* Validation results (also mapped to errno values by td_err_to_errno). */
typedef enum {
    TD_OK = 0,
    TD_E_SHORT,      /* fewer bytes than a header / than declared */
    TD_E_VERSION,    /* unsupported protocol version */
    TD_E_LENGTH,     /* declared length wrong for type, or != bytes received */
    TD_E_TYPE,       /* unexpected/unknown type */
    TD_E_RESERVED,   /* reserved field not zero */
    TD_E_SEQ,        /* reply does not echo the request sequence number */
} td_err_t;

/* Expected exact size of a request of the given type, or 0 if the type is unknown. */
size_t td_req_size(uint16_t type);
/* Expected exact size of the reply to a request of the given type, or 0 if unknown. */
size_t td_rep_size(uint16_t req_type);

void td_hdr_init(td_hdr_t *h, uint16_t type, uint32_t length, uint32_t seq);

/* Validate a received request: buf holds 'received' bytes. Type must be known. */
td_err_t td_req_check(const void *buf, size_t received);
/* Validate a reply to a request of req_type with sequence req_seq. */
td_err_t td_rep_check(const void *buf, size_t received, uint16_t req_type, uint32_t req_seq);

const char *td_err_str(td_err_t e);
int td_err_to_errno(td_err_t e);

#endif
