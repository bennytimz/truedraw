/* Host unit tests: TrueDraw IPC contract v1 validation (shared/ipc/td_ipc.c). */
#include <errno.h>
#include <string.h>
#include "td_ipc.h"
#include "tdtest.h"

int main(void)
{
    td_scale_read_req_t q;
    td_scale_read_rep_t p;

    /* layout is part of the contract */
    CHECK(sizeof(td_hdr_t) == 16);
    CHECK(sizeof(td_scale_read_rep_t) == 40);
    CHECK(TD_MSG_SCALE_READ > 0x1FF);          /* above QNX _IO_MAX */

    td_hdr_init(&q.hdr, TD_MSG_SCALE_READ, sizeof(q), 7);
    CHECK(td_req_check(&q, sizeof(q)) == TD_OK);
    CHECK(td_req_check(NULL, sizeof(q)) == TD_E_SHORT);
    CHECK(td_req_check(&q, 8) == TD_E_SHORT);

    q.hdr.version = 2;              CHECK(td_req_check(&q, sizeof(q)) == TD_E_VERSION);
    q.hdr.version = TD_IPC_VERSION; q.hdr.reserved = 1;
    CHECK(td_req_check(&q, sizeof(q)) == TD_E_RESERVED);
    q.hdr.reserved = 0; q.hdr.length = sizeof(q) + 4;
    CHECK(td_req_check(&q, sizeof(q)) == TD_E_LENGTH);          /* declared != expected */
    q.hdr.length = sizeof(q);
    CHECK(td_req_check(&q, sizeof(q) + 4) == TD_E_LENGTH);      /* trailing bytes */
    q.hdr.type = TD_MSG_BASE + 0x7F;
    CHECK(td_req_check(&q, sizeof(q)) == TD_E_TYPE);
    q.hdr.type = 0x0100;                                         /* a QNX _IO_* range type */
    CHECK(td_req_check(&q, sizeof(q)) == TD_E_TYPE);

    /* replies */
    td_hdr_init(&p.hdr, TD_MSG_SCALE_READ | TD_REPLY_BIT, sizeof(p), 7);
    CHECK(td_rep_check(&p, sizeof(p), TD_MSG_SCALE_READ, 7) == TD_OK);
    CHECK(td_rep_check(&p, sizeof(p), TD_MSG_SCALE_READ, 8) == TD_E_SEQ);       /* stale/out-of-order */
    CHECK(td_rep_check(&p, sizeof(p), TD_MSG_SET_LOAD, 7) == TD_E_TYPE);        /* wrong reply type  */
    p.hdr.type = TD_MSG_SCALE_READ;                                              /* missing reply bit */
    CHECK(td_rep_check(&p, sizeof(p), TD_MSG_SCALE_READ, 7) == TD_E_TYPE);
    p.hdr.type = TD_MSG_SCALE_READ | TD_REPLY_BIT; p.hdr.length = 16;
    CHECK(td_rep_check(&p, sizeof(p), TD_MSG_SCALE_READ, 7) == TD_E_LENGTH);

    /* errno mapping used on the wire */
    CHECK(td_err_to_errno(TD_E_TYPE) == ENOSYS);
    CHECK(td_err_to_errno(TD_E_LENGTH) == EBADMSG);
    CHECK(td_err_to_errno(TD_OK) == 0);
    CHECK(strcmp(td_err_str(TD_E_SEQ), "sequence number mismatch") == 0);

    TEST_MAIN_END("test_td_ipc");
}
