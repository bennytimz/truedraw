/* Shared server-side helpers for TrueDraw QNX processes. */
#ifndef TD_SERVER_H
#define TD_SERVER_H

#include <stddef.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include "td_ipc.h"

/* Application pulse codes (kernel codes are negative). */
#define TD_PULSE_TICK  (_PULSE_CODE_MINAVAIL + 1)

/*
 * Receive the next valid TrueDraw request on chid. Kernel pulses (DISCONNECT, UNBLOCK) and
 * invalid messages are handled here: invalid requests get MsgError() with the contract errno
 * and are logged under 'who'. Returns:
 *   > 0  rcvid of a request that passed td_req_check(); *len = its size
 *   0    an application pulse, copied to *pulse
 *  -1    MsgReceive failed (errno set)
 */
rcvid_t td_server_receive(int chid, void *buf, size_t bufsz, struct _msg_info *info, struct _pulse *pulse,
                          size_t *len, const char *who);

/* Prepare a reply header for request 'req' (zeroes the whole reply). */
void td_reply_prep(void *rep, size_t rep_len, const td_hdr_t *req);

/* Executable path of the sending process (from /proc/<pid>/exefile), or "" if unknown. */
const char *td_sender_exe(pid_t pid, char *buf, size_t n);
/* 1 if the sender's executable basename equals one of the comma-separated names. */
int td_sender_is(pid_t pid, const char *names);

/* Periodic pulse on chid every period_ns (CLOCK_MONOTONIC). Returns timer id or -1. */
int td_tick_timer(int chid, uint64_t period_ns);

/* Structured log line: "<src> t_ns=<monotonic> ev=<ev> <fmt...>" to stdout, flushed. */
void td_log(const char *src, const char *ev, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

#endif
