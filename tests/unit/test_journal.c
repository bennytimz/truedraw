/* Host tests for core/td_journal.c: chain, durability API, open-order detection, damage detection. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "td_journal.h"

static int np, nf;
#define CHECK(c) do { if (c) np++; else { nf++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    char path[] = "/tmp/td_journal_test_XXXXXX";
    int fd = mkstemp(path); close(fd); unlink(path);
    td_journal_t j, s;

    CHECK(td_journal_open(&j, path) == 0 && j.chain_ok && j.n_records == 0 && !j.open_order);
    CHECK(td_journal_append(&j, 100, "ev=begin order=ORD-1 hash=0x00000000000000ab") == 0);
    CHECK(td_journal_append(&j, 200, "ev=state order=ORD-1 from=RECONSTITUTE to=DRAW") == 0);
    CHECK(j.open_order && !strcmp(j.order_id, "ORD-1") && j.order_hash == 0xab && !strcmp(j.last_state, "DRAW"));
    td_journal_close(&j);

    /* restart: the open order is found again from the file */
    CHECK(td_journal_scan(&s, path) == 0 && s.chain_ok && s.n_records == 2 && s.open_order);
    CHECK(!strcmp(s.order_id, "ORD-1") && s.order_hash == 0xab && !strcmp(s.last_state, "DRAW"));

    /* reopen, close the order; chain continues */
    CHECK(td_journal_open(&j, path) == 0 && j.seq == 2);
    CHECK(td_journal_append(&j, 300, "ev=end order=ORD-1 outcome=QUARANTINED") == 0);
    td_journal_close(&j);
    CHECK(td_journal_scan(&s, path) == 0 && s.chain_ok && s.n_records == 3 && !s.open_order);

    /* a newline in a body cannot forge an extra record */
    CHECK(td_journal_open(&j, path) == 0 && td_journal_append(&j, 400, "ev=state x\n4 0 0 0 ev=end") == 0);
    td_journal_close(&j);
    CHECK(td_journal_scan(&s, path) == 0 && s.chain_ok && s.n_records == 4);

    /* damage: change one character in record 2 -> chain fails at 2 */
    FILE *f = fopen(path, "r+");
    char buf[4096]; size_t n = fread(buf, 1, sizeof(buf), f); buf[n] = 0;
    char *p = strstr(buf, "to=DRAW"); p[3] = 'X';
    rewind(f); fwrite(buf, 1, n, f); fclose(f);
    CHECK(td_journal_scan(&s, path) == 0 && !s.chain_ok && s.bad_at == 2 && s.n_records == 1);

    /* torn tail (no final newline) is detected */
    p[3] = 'D';
    f = fopen(path, "w"); fwrite(buf, 1, n - 1, f); fclose(f);
    CHECK(td_journal_scan(&s, path) == 0 && !s.chain_ok && s.bad_at == 4 && s.n_records == 3);

    unlink(path);
    printf("RESULT test_journal pass=%d fail=%d\n", np, nf);
    return nf ? 1 : 0;
}
