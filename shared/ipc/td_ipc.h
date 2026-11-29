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

#define TD_IPC_VERSION   1u
#define TD_MSG_BASE      0x1000u   /* > _IO_MAX (0x1FF) */
#define TD_REPLY_BIT     0x8000u

/* Name registered by the plant with name_attach(): /dev/name/local/truedraw_plant */
#define TD_PLANT_NAME    "truedraw_plant"

typedef enum {
    TD_MSG_SCALE_READ = TD_MSG_BASE + 0x01, /* scale driver -> plant: sample the load cell   */
    TD_MSG_SET_LOAD   = TD_MSG_BASE + 0x02, /* test/fault hook -> plant: set true pan mass   */
    TD_MSG_SET_FAULT  = TD_MSG_BASE + 0x03, /* test/fault hook -> plant: inject scale fault  */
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
