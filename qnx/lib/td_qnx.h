/* QNX-specific helpers shared by TrueDraw processes. */
#ifndef TD_QNX_H
#define TD_QNX_H

#include <stddef.h>
#include <stdint.h>
#include "td_ipc.h"

/* CLOCK_MONOTONIC in nanoseconds. */
uint64_t td_now_ns(void);

/*
 * Send a TrueDraw request and wait for its reply, bounded by timeout_ns
 * (TimerTimeout on SEND|REPLY states). The reply is validated with td_rep_check().
 * Returns 0 on success, or -1 with errno set:
 *   ETIMEDOUT  no reply within timeout_ns
 *   EBADMSG/EPROTO/ENOSYS  reply failed contract validation
 *   anything MsgSend() can return (ESRCH, EBADF, ...)
 * The request header's seq must already be set.
 */
int td_send(int coid, const void *req, size_t req_len, void *rep, size_t rep_len, uint64_t timeout_ns);
extern __thread uint64_t td_ipc_ns;

#endif
