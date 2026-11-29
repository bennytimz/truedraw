#define _POSIX_C_SOURCE 200809L
#include "td_journal.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint64_t fnv(const char *s, size_t n)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 0x100000001b3ull; }
    return h;
}

static uint64_t rec_hash(uint64_t seq, uint64_t prev, uint64_t t_ns, const char *body)
{
    char buf[TD_JOURNAL_LINE + 64];
    int n = snprintf(buf, sizeof(buf), "%" PRIu64 " %016" PRIx64 " %" PRIu64 " %s", seq, prev, t_ns, body);
    return fnv(buf, n < 0 ? 0 : (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
}

/* value of key=... in body (up to space), into out */
static int kv(const char *body, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    for (const char *p = body; (p = strstr(p, key)) != NULL; p += kl) {
        if ((p == body || p[-1] == ' ') && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t l = strcspn(v, " \n");
            if (l >= n) l = n - 1;
            memcpy(out, v, l); out[l] = 0;
            return 0;
        }
    }
    out[0] = 0;
    return -1;
}

static void scan_body(td_journal_t *j, const char *body)
{
    char ev[16], v[64];
    kv(body, "ev", ev, sizeof(ev));
    if (!strcmp(ev, "begin")) {
        j->open_order = 1;
        kv(body, "order", j->order_id, sizeof(j->order_id));
        kv(body, "hash", v, sizeof(v));
        j->order_hash = strtoull(v, NULL, 16);
        snprintf(j->last_state, sizeof(j->last_state), "BEGIN");
    } else if (!strcmp(ev, "state") && j->open_order) {
        kv(body, "to", j->last_state, sizeof(j->last_state));
    } else if (!strcmp(ev, "end")) {
        j->open_order = 0;
    }
}

static int scan_fd(td_journal_t *j, FILE *f)
{
    char line[TD_JOURNAL_LINE + 96];
    j->chain_ok = 1;
    while (fgets(line, sizeof(line), f)) {
        uint64_t seq, prev, h, t;
        int off = 0;
        size_t l = strlen(line);
        if (l == 0 || line[l - 1] != '\n') { j->chain_ok = 0; if (!j->bad_at) j->bad_at = j->seq + 1; break; }   /* torn tail */
        line[l - 1] = 0;
        if (sscanf(line, "%" SCNu64 " %" SCNx64 " %" SCNx64 " %" SCNu64 " %n", &seq, &prev, &h, &t, &off) != 4 || off == 0 ||
            seq != j->seq + 1 || prev != j->last_hash || rec_hash(seq, prev, t, line + off) != h) {
            j->chain_ok = 0;
            if (!j->bad_at) j->bad_at = j->seq + 1;
            break;
        }
        j->seq = seq; j->last_hash = h; j->n_records++;
        scan_body(j, line + off);
    }
    return 0;
}

int td_journal_scan(td_journal_t *j, const char *path)
{
    memset(j, 0, sizeof(*j));
    j->fd = -1;
    FILE *f = fopen(path, "r");
    if (!f) { if (errno == ENOENT) { j->chain_ok = 1; return 0; } return -1; }
    scan_fd(j, f);
    fclose(f);
    return 0;
}

int td_journal_open(td_journal_t *j, const char *path)
{
    if (td_journal_scan(j, path) == -1) return -1;
    j->fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0640);
    return j->fd == -1 ? -1 : 0;
}

int td_journal_append(td_journal_t *j, uint64_t t_ns, const char *fmt, ...)
{
    if (j->fd == -1) { errno = EBADF; return -1; }
    char body[TD_JOURNAL_LINE], line[TD_JOURNAL_LINE + 96];
    va_list ap;
    va_start(ap, fmt); vsnprintf(body, sizeof(body), fmt, ap); va_end(ap);
    for (char *p = body; *p; p++) if (*p == '\n') *p = ' ';
    uint64_t seq = j->seq + 1, h = rec_hash(seq, j->last_hash, t_ns, body);
    int n = snprintf(line, sizeof(line), "%" PRIu64 " %016" PRIx64 " %016" PRIx64 " %" PRIu64 " %s\n", seq, j->last_hash, h, t_ns, body);
    if (n < 0 || (size_t)n >= sizeof(line)) { errno = EOVERFLOW; return -1; }
    if (write(j->fd, line, (size_t)n) != n) return -1;
    if (fsync(j->fd) == -1) return -1;
    j->seq = seq; j->last_hash = h; j->n_records++;
    scan_body(j, body);
    return 0;
}

void td_journal_close(td_journal_t *j)
{
    if (j->fd != -1) close(j->fd);
    j->fd = -1;
}
