/*
 * Controller journal: append-only, hash-chained text records, each made durable with fsync() before
 * the call returns. On the target it lives on /data (QNX Power-Safe filesystem, qnx6).
 *
 * Record:  <seq> <prev_hash> <hash> <t_ns> <body>\n
 *          hash = FNV-1a 64 over "<seq> <prev_hash> <t_ns> <body>"; the first prev_hash is 0.
 * The chain makes accidental damage and naive edits detectable (tamper-EVIDENT); it is not
 * tamper-proof: anyone who can write the file can recompute the chain.
 *
 * Bodies used by the controller (key=value):
 *   ev=begin order=<id> hash=0x<16> ...        motion is about to start for this order
 *   ev=state order=<id> from=<S> to=<S> ...    transition while the order is open
 *   ev=end   order=<id> outcome=<OUTCOME> ...  the order is closed (released / quarantined / abandoned)
 *   ev=recover ...                             a restart found an open order
 * A journal records what the SOFTWARE intended and observed; it is not proof of the physical state.
 */
#ifndef TD_JOURNAL_H
#define TD_JOURNAL_H

#include <stdint.h>
#include "td_ipc.h"

#define TD_JOURNAL_LINE 1024

typedef struct {
    int      fd;
    uint64_t seq;            /* last sequence number (0 = empty) */
    uint64_t last_hash;
    /* scan results (td_journal_open) */
    int      chain_ok;       /* 1 = every record verified */
    uint64_t n_records;
    uint64_t bad_at;         /* first record that failed verification (0 = none) */
    int      open_order;     /* last begin has no matching end */
    char     order_id[TD_ID_LEN];
    uint64_t order_hash;
    char     last_state[24]; /* last "to=" state of the open order */
} td_journal_t;

/* Open (create) the journal, verify the existing chain, find an open order. 0 ok, -1 errno. */
int  td_journal_open(td_journal_t *j, const char *path);
/* Verify and scan only (no fd kept). Used by tests and tools. */
int  td_journal_scan(td_journal_t *j, const char *path);
/* Append one record and fsync it. 0 ok, -1 errno. */
int  td_journal_append(td_journal_t *j, uint64_t t_ns, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void td_journal_close(td_journal_t *j);

#endif
