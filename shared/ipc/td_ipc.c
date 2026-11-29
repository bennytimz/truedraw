/* TrueDraw IPC contract v1: validation. Portable C; see td_ipc.h. */
#include "td_ipc.h"

#include <errno.h>
#include <string.h>

#ifndef EPROTO
#define EPROTO EINVAL
#endif

size_t td_req_size(uint16_t type)
{
    switch (type) {
    case TD_MSG_SCALE_READ: return sizeof(td_scale_read_req_t);
    case TD_MSG_SET_LOAD:   return sizeof(td_set_load_req_t);
    case TD_MSG_SET_FAULT:  return sizeof(td_set_fault_req_t);
    default:                return 0;
    }
}

size_t td_rep_size(uint16_t req_type)
{
    switch (req_type) {
    case TD_MSG_SCALE_READ: return sizeof(td_scale_read_rep_t);
    case TD_MSG_SET_LOAD:
    case TD_MSG_SET_FAULT:  return sizeof(td_ack_rep_t);
    default:                return 0;
    }
}

void td_hdr_init(td_hdr_t *h, uint16_t type, uint32_t length, uint32_t seq)
{
    memset(h, 0, sizeof(*h));
    h->type = type;
    h->version = TD_IPC_VERSION;
    h->length = length;
    h->seq = seq;
}

static td_err_t check_common(const td_hdr_t *h, size_t received, size_t expect)
{
    if (h->version != TD_IPC_VERSION) return TD_E_VERSION;
    if (h->reserved != 0)             return TD_E_RESERVED;
    if (h->length != expect)          return TD_E_LENGTH;
    if (received < expect)            return TD_E_SHORT;
    if (received != expect)           return TD_E_LENGTH;
    return TD_OK;
}

td_err_t td_req_check(const void *buf, size_t received)
{
    td_hdr_t h;
    if (buf == NULL || received < sizeof(td_hdr_t)) return TD_E_SHORT;
    memcpy(&h, buf, sizeof(h));
    size_t expect = td_req_size(h.type);
    if (expect == 0) return TD_E_TYPE;
    return check_common(&h, received, expect);
}

td_err_t td_rep_check(const void *buf, size_t received, uint16_t req_type, uint32_t req_seq)
{
    td_hdr_t h;
    if (buf == NULL || received < sizeof(td_hdr_t)) return TD_E_SHORT;
    memcpy(&h, buf, sizeof(h));
    size_t expect = td_rep_size(req_type);
    if (expect == 0 || h.type != (uint16_t)(req_type | TD_REPLY_BIT)) return TD_E_TYPE;
    td_err_t e = check_common(&h, received, expect);
    if (e != TD_OK) return e;
    if (h.seq != req_seq) return TD_E_SEQ;
    return TD_OK;
}

const char *td_err_str(td_err_t e)
{
    switch (e) {
    case TD_OK:          return "ok";
    case TD_E_SHORT:     return "message too short";
    case TD_E_VERSION:   return "unsupported protocol version";
    case TD_E_LENGTH:    return "length mismatch";
    case TD_E_TYPE:      return "unexpected message type";
    case TD_E_RESERVED:  return "reserved field not zero";
    case TD_E_SEQ:       return "sequence number mismatch";
    }
    return "unknown";
}

int td_err_to_errno(td_err_t e)
{
    switch (e) {
    case TD_OK:          return 0;
    case TD_E_SHORT:
    case TD_E_LENGTH:
    case TD_E_RESERVED:  return EBADMSG;
    case TD_E_VERSION:   return EPROTO;
    case TD_E_TYPE:      return ENOSYS;
    case TD_E_SEQ:       return EBADMSG;
    }
    return EINVAL;
}
