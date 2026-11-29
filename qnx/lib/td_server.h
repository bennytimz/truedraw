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

/*
 * Sender identity.
 *   TD_ID_SECPOL : the security policy (compiled, or secpolgenerate's live one) resolves the TrueDraw
 *                  types. The sender is
 *                  identified ONLY by the kernel-supplied security type in _msg_info.type_id
 *                  (name "controller" means type "controller_t"). Unknown/unresolvable => denied.
 *                  Strong ONLY on a --secpol=secure image, where settypeid limits who may take a type;
 *                  in "open" (generation) mode any process may switch to any type.
 *   TD_ID_EXEFILE: no such policy (no-policy image, or secpolgenerate "open" mode). Falls back to
 *                  the /proc/<pid>/exefile basename, which is SPOOFABLE (any process can be named
 *                  "controller"). Logged as weak at start-up.
 */
typedef enum { TD_ID_EXEFILE = 0, TD_ID_SECPOL = 1 } td_id_mode_t;
/* Decide the mode once (call at start-up, before serving); logs "identity mode=..." under who. */
td_id_mode_t td_identity_init(const char *who);
td_id_mode_t td_identity_mode(void);
/* 1 if the sender is one of the comma-separated names (see modes above). */
int td_sender_is(const struct _msg_info *info, const char *names);
/* Human-readable sender description for logs: "type=<name>" or "exe=<path>". */
const char *td_sender_desc(const struct _msg_info *info, char *buf, size_t n);

/* Periodic pulse on chid every period_ns (CLOCK_MONOTONIC). Returns timer id or -1. */
/* Periodic pulse on chid. prio > 0: the pulse (and so the receiving thread) runs at that priority;
 * prio <= 0: inherit the creating thread's priority. */
int td_tick_timer(int chid, uint64_t period_ns, int prio);

/* Structured log line: "<src> t_ns=<monotonic> ev=<ev> <fmt...>" to stdout, flushed. */
void td_log(const char *src, const char *ev, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
extern __thread uint64_t td_log_ns;
/* Switch td_log to a bounded queue + SCHED_OTHER writer thread (real-time callers never block on the file). 0 = ok. */
int td_log_async(void);

#endif
