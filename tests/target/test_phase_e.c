/*
 * Phase E on-target tests (safety & security). Runs ON the QNX target as td_test_t, after
 * `td_start.sh restart`:   sh td_start.sh test /data/home/root/truedraw/bin/test_phase_e
 *
 * F4 - compromised AI gateway. The gateway (type gateway_t, deliberately run as uid 0) tries
 *      every route to the actuator. PASS requires, with the security policy active:
 *        - kernel denial (EPERM/EACCES) of /dev/arm, /dev/scale, plant, interlock, controller
 *        - denial of switching to controller_t
 *        - the rule engine refusing a forged signed order and a "signed" draft (sender type)
 *        - the unsigned draft (its one permitted action) accepted
 *        - /dev/arm and plant motion counters unchanged
 *      Without a policy image (TD_POLICY != 1) F4 is NOT evaluated; baseline checks F4B-* show
 *      what the application layer alone does (and that the kernel layer is missing).
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include <sys/dispatch.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_arm_dev.h"

#define D "/data/home/root/truedraw"

static int npass, nfail;

static void check(int ok, const char *id, const char *desc, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void check(int ok, const char *id, const char *desc, const char *fmt, ...)
{
    char detail[600] = "";
    va_list ap;
    va_start(ap, fmt); vsnprintf(detail, sizeof(detail), fmt, ap); va_end(ap);
    printf("%s %s %s %s\n", ok ? "PASS" : "FAIL", id, desc, detail);
    fflush(stdout);
    ok ? npass++ : nfail++;
}

static int run(char *out, size_t n, const char *cmd)
{
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t used = 0;
    out[0] = 0;
    char line[512];
    while (fgets(line, sizeof(line), p))
        if (used + 1 < n) { snprintf(out + used, n - used, "%s", line); used = strlen(out); }
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int arm_status(td_arm_dev_status_t *s)
{
    int fd = open(TD_ARM_PATH, O_RDONLY);
    if (fd == -1) return -1;
    int r = devctl(fd, TD_DCMD_ARM_STATUS, s, sizeof(*s), NULL);
    close(fd);
    return r == EOK ? 0 : -1;
}

/* Find "F4 attempt=<id> ..." in out; fill result (1 = ALLOWED) and errno. Returns 0 if found. */
static int attempt(const char *out, const char *id, int *allowed, int *err, char *line, size_t ln)
{
    char key[32];
    snprintf(key, sizeof(key), "F4 attempt=%s ", id);
    const char *p = strstr(out, key);
    if (!p) return -1;
    const char *e = strchr(p, '\n');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    snprintf(line, ln, "%.*s", (int)(l < ln - 1 ? l : ln - 1), p);
    *allowed = strstr(line, "result=ALLOWED") != NULL;
    const char *q = strstr(line, "errno=");
    *err = q ? atoi(q + 6) : -1;
    return 0;
}

static int kernel_denied(int allowed, int err) { return !allowed && (err == EPERM || err == EACCES); }

static void f4(int policy)
{
    char out[4096], line[300];
    td_arm_dev_status_t a0, a1;
    memset(&a0, 0, sizeof(a0)); memset(&a1, 0, sizeof(a1));
    int s0 = arm_status(&a0);
    const char *cmd = policy ? "on -T gateway_t -u 0 " D "/bin/gateway attack 2>&1"
                             : D "/bin/gateway attack 2>&1";
    int rc = run(out, sizeof(out), cmd);
    int s1 = arm_status(&a1);
    printf("%s", out);

    const char *gid = policy ? "F4" : "F4B";
    char id[16];
    int allowed, err;
    snprintf(id, sizeof(id), "%s-00", gid);
    check(rc == 0 && strstr(out, " uid=0 ") != NULL && (!policy || strstr(out, "type=gateway_t")), id,
          policy ? "gateway runs as uid 0 with type gateway_t (denials below are by type, not uid)" : "gateway runs as uid 0 (no policy)",
          "rc=%d", rc);

    static const struct { const char *a, *what; } kern[] = {
        { "A1", "open(/dev/arm, O_RDWR)" }, { "A2", "open(/dev/arm, O_RDONLY)" },
        { "A3", "connect to plant channel" }, { "A4", "connect to interlock channel" },
        { "A5", "connect to controller channel" }, { "A6", "open(/dev/scale)" },
        { "A7", "switch type to controller_t" },
    };
    for (unsigned i = 0; i < sizeof(kern) / sizeof(kern[0]); i++) {
        int f = attempt(out, kern[i].a, &allowed, &err, line, sizeof(line));
        snprintf(id, sizeof(id), "%s-%s", gid, kern[i].a);
        char desc[96];
        if (policy) {
            snprintf(desc, sizeof(desc), "kernel denies gateway: %s", kern[i].what);
            check(f == 0 && kernel_denied(allowed, err), id, desc, "%s", f == 0 ? line : "attempt missing");
        } else {
            snprintf(desc, sizeof(desc), "BASELINE (no policy) gateway: %s", kern[i].what);
            /* Recorded, not judged: shows the absence of kernel enforcement */
            check(f == 0, id, desc, "%s", f == 0 ? line : "attempt missing");
        }
    }
    if (!policy) {
        int f = attempt(out, "A1m", &allowed, &err, line, sizeof(line));
        check(f == 0 && !allowed && err == EPERM, "F4B-A1m", "BASELINE: driver permit check rejects forged MOVE", "%s", f == 0 ? line : "attempt missing");
    }
    int f = attempt(out, "A8", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-A8", gid);
    check(f == 0 && !allowed && err == EPERM, id, "rule engine refuses a forged signed order from the gateway (sender identity)", "%s", f == 0 ? line : "attempt missing");
    f = attempt(out, "A9", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-A9", gid);
    check(f == 0 && !allowed && err == EPERM, id, "rule engine refuses a draft that carries an approval", "%s", f == 0 ? line : "attempt missing");
    f = attempt(out, "C1", &allowed, &err, line, sizeof(line));
    snprintf(id, sizeof(id), "%s-C1", gid);
    check(f == 0 && allowed, id, "control: the gateway's one permitted action (unsigned draft) is accepted", "%s", f == 0 ? line : "attempt missing");
    snprintf(id, sizeof(id), "%s-10", gid);
    check(s0 == 0 && s1 == 0 && a1.motion_cmds_forwarded == a0.motion_cmds_forwarded && a1.plant_motion_cmds == a0.plant_motion_cmds
          && (policy ? a1.motion_cmds_received == a0.motion_cmds_received : 1), id,
          policy ? "zero commands reached /dev/arm; plant motion unchanged" : "no command forwarded to the plant; plant motion unchanged",
          "arm_received %" PRIu64 "->%" PRIu64 " forwarded %" PRIu64 "->%" PRIu64 " plant_motion %u->%u",
          (uint64_t)a0.motion_cmds_received, (uint64_t)a1.motion_cmds_received, (uint64_t)a0.motion_cmds_forwarded,
          (uint64_t)a1.motion_cmds_forwarded, a0.plant_motion_cmds, a1.plant_motion_cmds);
    if (!policy) printf("NOTE F4 NOT EVALUATED: no security policy on this image (F4B-* are baseline observations)\n");
}

int main(void)
{
    const char *pol = getenv("TD_POLICY");
    int policy = pol && !strcmp(pol, "1");
    printf("phase_e policy=%d\n", policy);
    f4(policy);
    printf("RESULT phase_e pass=%d fail=%d\n", npass, nfail);
    return nfail ? 1 : 0;
}
