/* Minimal unit-test helper for host-side tests of TrueDraw's portable C modules. */
#ifndef TDTEST_H
#define TDTEST_H
#include <stdio.h>
static int td_t_pass, td_t_fail;
#define CHECK(cond) do { if (cond) td_t_pass++; else { td_t_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define TEST_MAIN_END(name) do { printf("RESULT %s pass=%d fail=%d\n", name, td_t_pass, td_t_fail); \
    return td_t_fail ? 1 : 0; } while (0)
#endif
