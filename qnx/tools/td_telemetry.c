/*
 * td_telemetry: read /dev/scale periodically and emit one JSON line per sample on stdout.
 * This is TrueDraw's telemetry line format v1 (consumed later by the read-only bridge).
 *
 *   td_telemetry [-n count] [-p period_ms]        scale samples only (format v1)
 *   td_telemetry -s [-n count] [-p period_ms]     whole-cell snapshot per period (format v2, for the console bridge):
 *       {"v":2,"t_ns":..,"ctrl":{..},"ilk":{..},"arm":{..},"scale":{..}}   (-n 0 = forever)
 *     Every source is a READ-ONLY status query (CTRL_STATUS, ILK_STATUS, plant ARM_STATUS, /dev/scale READ). Under
 *     the security policy it runs as td_telemetry_t, which can reach those channels but is not an accepted sender
 *     for any command (ack, submit, fault hooks), and has no channel to /dev/arm.
 *     A source that does not answer is reported as {"ok":0,"errno":n}: never a repeated old value.
 *
 * Fields: v (format version), t_ns (target CLOCK_MONOTONIC), src, origin ("simulated" =
 * value comes from the simulated plant), seq, mass_ug, age_ns, flags[], fails, errno.
 * The line is opened read-only; telemetry never writes to a device.
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>

#include "td_ipc.h"
#include "td_qnx.h"
#include "td_scale_dev.h"
#include "td_interlock.h"
#include "td_sm.h"
#include <sys/dispatch.h>

static uint32_t seq = 1;
static int coid_ctrl = -1, coid_ilk = -1, coid_plant = -1;

static int q(int *coid, const char *name, uint16_t type, void *rep, size_t replen)
{
    if (*coid == -1 && (*coid = name_open(name, 0)) == -1) return errno ? errno : EIO;
    td_simple_req_t req;
    td_hdr_init(&req.hdr, type, sizeof(req), seq++);
    if (td_send(*coid, &req, sizeof(req), rep, replen, 50ull * 1000000ull) == -1) {
        int e = errno ? errno : EIO;
        name_close(*coid); *coid = -1;
        return e;
    }
    return 0;
}

static void jstr(const char *s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') { putchar('\\'); putchar(*s); }
        else if ((unsigned char)*s < 0x20) printf("\\u%04x", *s);
        else putchar(*s);
    }
    putchar('"');
}

static void snapshot(int fd)
{
    printf("{\"v\":2,\"t_ns\":%" PRIu64, td_now_ns());
    td_ctrl_status_rep_t c;
    int e = q(&coid_ctrl, TD_CTRL_NAME, TD_MSG_CTRL_STATUS, &c, sizeof(c));
    if (e) printf(",\"ctrl\":{\"ok\":0,\"errno\":%d}", e);
    else {
        printf(",\"ctrl\":{\"ok\":1,\"origin\":\"software\",\"state\":\"%s\",\"safety\":%d,\"order\":", td_state_str(c.state), td_sm_is_safety(c.state));
        jstr(c.order_id);
        printf(",\"order_hash\":\"0x%016" PRIx64 "\",\"last\":", c.order_hash);
        jstr(c.last_event);
        printf(",\"transitions\":%" PRIu64 ",\"rejected\":%" PRIu64 ",\"ticks\":%" PRIu64 ",\"overruns\":%" PRIu64
               ",\"period_ns\":%" PRIu64 ",\"max_late_ns\":%" PRIu64 ",\"max_exec_ns\":%" PRIu64 ",\"late_hist\":[",
               (uint64_t)c.n_transitions, (uint64_t)c.n_rejected_transitions, (uint64_t)c.n_ticks, (uint64_t)c.n_overruns,
               (uint64_t)c.period_ns, (uint64_t)c.max_late_ns, (uint64_t)c.max_exec_ns);
        for (int i = 0; i < 8; i++) printf("%s%" PRIu64, i ? "," : "", (uint64_t)c.late_hist[i]);
        printf("],\"journal_records\":%" PRIu64 ",\"journal_queue_max\":%" PRIu64 ",\"journal_errors\":%" PRIu64,
               (uint64_t)c.journal_records, (uint64_t)c.journal_queue_max, (uint64_t)c.journal_errors);
        /* loop-timing window since the last operator reset (since-start values above are never reset) */
        printf(",\"win\":{\"start_ns\":%" PRIu64 ",\"ticks\":%" PRIu64 ",\"overruns\":%" PRIu64 ",\"max_late_ns\":%" PRIu64
               ",\"max_exec_ns\":%" PRIu64 ",\"worst_log_ns\":%" PRIu64 ",\"worst_lock_ns\":%" PRIu64 ",\"worst_ipc_ns\":%" PRIu64 ",\"worst_scale_ns\":%" PRIu64 ",\"worst_arm_ns\":%" PRIu64 ",\"worst_state\":\"%s\",\"resets\":%u,\"late_hist\":[",
               (uint64_t)c.win_start_ns, (uint64_t)c.win_ticks, (uint64_t)c.win_overruns, (uint64_t)c.win_max_late_ns,
               (uint64_t)c.win_max_exec_ns, (uint64_t)c.worst_exec_log_ns, (uint64_t)c.worst_exec_lock_ns,
               (uint64_t)c.worst_exec_ipc_ns, (uint64_t)c.worst_exec_scale_ns, (uint64_t)c.worst_exec_arm_ns,
               td_state_str(c.worst_exec_state), c.n_stat_resets);
        for (int i = 0; i < 8; i++) printf("%s%" PRIu64, i ? "," : "", (uint64_t)c.win_late_hist[i]);
        printf("],\"worst_stall_ns\":%" PRIu64 ",\"stalls\":%" PRIu64 ",\"stall_max_ns\":%" PRIu64 ",\"age_ns\":%" PRIu64 "}",
               (uint64_t)c.worst_exec_stall_ns, (uint64_t)c.win_stalls, (uint64_t)c.win_stall_max_ns,
               (uint64_t)(c.now_ns > c.win_start_ns ? c.now_ns - c.win_start_ns : 0));
        printf(",\"stalls\":%" PRIu64 ",\"stall_max_ns\":%" PRIu64 ",\"final_volume_ul\":%d,\"dose_mg\":%d}",
               (uint64_t)c.stalls, (uint64_t)c.stall_max_ns, c.order_final_volume_ul, c.order_dose_mg);
    }
    td_ilk_rep_t k;
    e = q(&coid_ilk, TD_ILK_NAME, TD_MSG_ILK_STATUS, &k, sizeof(k));
    if (e) printf(",\"ilk\":{\"ok\":0,\"errno\":%d}", e);
    else {
        char rs[160];
        k.detail[sizeof(k.detail) - 1] = 0;
        printf(",\"ilk\":{\"ok\":1,\"origin\":\"software\",\"state\":\"%s\",\"reasons\":\"%s\",\"permit_seq\":%u,\"order_hash\":\"0x%016" PRIx64
               "\",\"arms\":%" PRIu64 ",\"trips\":%" PRIu64 ",\"permit_ok\":%" PRIu64 ",\"permit_denied\":%" PRIu64 ",\"identity_rejects\":%" PRIu64 ",\"detail\":",
               td_ilk_state_str(k.ilk_state), td_ilk_reason_str(k.reasons, rs, sizeof(rs)), k.permit_seq, k.order_hash, (uint64_t)k.n_arms,
               (uint64_t)k.n_trips, (uint64_t)k.n_permit_ok, (uint64_t)k.n_permit_denied, (uint64_t)k.n_identity_rejects);
        jstr(k.detail);
        printf("}");
    }
    td_arm_status_rep_t a;
    e = q(&coid_plant, TD_PLANT_NAME, TD_MSG_ARM_STATUS, &a, sizeof(a));
    if (e) printf(",\"arm\":{\"ok\":0,\"errno\":%d}", e);
    else printf(",\"arm\":{\"ok\":1,\"origin\":\"simulated\",\"t_ns\":%" PRIu64 ",\"station\":%u,\"target_station\":%u,\"moving\":%u,\"plunger_active\":%u"
                ",\"syringe_ul\":%d,\"plunger_remaining_ul\":%d,\"force_mn\":%d,\"force_limit_mn\":%d,\"sash_closed\":%u,\"motion_cmds\":%u,\"stop_cmds\":%u"
                ",\"q1_mdeg\":%d,\"q2_mdeg\":%d,\"plunger_stuck\":%u,\"diluent_vial_ul\":%d,\"drug_vial_ul\":%d}",
                (uint64_t)a.t_ns, a.station, a.target_station, a.moving, a.plunger_active, a.syringe_ul, a.plunger_remaining_ul, a.force_mn, TD_PLUNGER_FORCE_LIMIT_MN,
                a.sash_closed, a.motion_cmds, a.stop_cmds, a.q1_mdeg, a.q2_mdeg, a.plunger_stuck, a.diluent_vial_ul, a.drug_vial_ul);
    td_kit_rep_t kit;
    e = q(&coid_plant, TD_PLANT_NAME, TD_MSG_KIT_READ, &kit, sizeof(kit));
    if (e) printf(",\"kit\":{\"ok\":0,\"errno\":%d}", e);
    else {
        kit.drug[TD_BARCODE_LEN - 1] = 0; kit.diluent[TD_BARCODE_LEN - 1] = 0; kit.spare[TD_BARCODE_LEN - 1] = 0;
        printf(",\"kit\":{\"ok\":1,\"origin\":\"simulated\",\"drug\":"); jstr(kit.drug); printf(",\"diluent\":"); jstr(kit.diluent); printf(",\"spare\":"); jstr(kit.spare); printf("}");
    }
    td_scale_sample_t sm;
    e = fd == -1 ? ENODEV : devctl(fd, TD_DCMD_SCALE_READ, &sm, sizeof(sm), NULL);
    if (e) printf(",\"scale\":{\"ok\":0,\"errno\":%d}", e);
    else printf(",\"scale\":{\"ok\":1,\"origin\":\"simulated\",\"seq\":%" PRIu64 ",\"mass_ug\":%" PRId64 ",\"age_ns\":%" PRIu64
                ",\"valid\":%d,\"stale\":%d,\"fault\":%d,\"fails\":%u}", sm.seq, sm.mass_ug, sm.age_ns, !!(sm.flags & TD_SCALE_F_VALID),
                !!(sm.flags & TD_SCALE_F_STALE), !!(sm.flags & TD_SCALE_F_FAULT), sm.consecutive_failures);
    printf("}\n");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    long count = 10, period_ms = 100;
    int c, stream = 0;
    while ((c = getopt(argc, argv, "sn:p:")) != -1) {
        switch (c) {
        case 's': stream = 1; break;
        case 'n': count = strtol(optarg, NULL, 0); break;
        case 'p': period_ms = strtol(optarg, NULL, 0); break;
        default: fprintf(stderr, "usage: %s [-s] [-n count] [-p period_ms]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    if (period_ms < 1) period_ms = 1;

    int fd = open(TD_SCALE_PATH, O_RDONLY);
    if (stream) {
        struct timespec nx;
        clock_gettime(CLOCK_MONOTONIC, &nx);
        for (long i = 0; count <= 0 || i < count; i++) {
            if (fd == -1) fd = open(TD_SCALE_PATH, O_RDONLY);
            snapshot(fd);
            nx.tv_nsec += period_ms * 1000000L;
            while (nx.tv_nsec >= 1000000000L) { nx.tv_nsec -= 1000000000L; nx.tv_sec++; }
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &nx, NULL);
        }
        return EXIT_SUCCESS;
    }
    if (fd == -1) { perror("td_telemetry: open " TD_SCALE_PATH); return EXIT_FAILURE; }

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (long i = 0; count <= 0 || i < count; i++) {
        td_scale_sample_t s;
        int r = devctl(fd, TD_DCMD_SCALE_READ, &s, sizeof(s), NULL);
        if (r != EOK) {
            printf("{\"v\":1,\"t_ns\":%" PRIu64 ",\"src\":\"scale\",\"error\":%d}\n", td_now_ns(), r);
        } else {
            printf("{\"v\":1,\"t_ns\":%" PRIu64 ",\"src\":\"scale\",\"origin\":\"simulated\",\"seq\":%" PRIu64
                   ",\"mass_ug\":%" PRId64 ",\"age_ns\":%" PRIu64 ",\"flags\":[%s%s%s%s%s],\"fails\":%u,\"errno\":%d}\n",
                   td_now_ns(), s.seq, s.mass_ug, s.age_ns,
                   (s.flags & TD_SCALE_F_VALID) ? "\"VALID\"" : "",
                   (s.flags & TD_SCALE_F_VALID) && (s.flags & ~TD_SCALE_F_VALID) ? "," : "",
                   (s.flags & TD_SCALE_F_STALE) ? "\"STALE\"" : "",
                   (s.flags & TD_SCALE_F_STALE) && (s.flags & TD_SCALE_F_FAULT) ? "," : "",
                   (s.flags & TD_SCALE_F_FAULT) ? "\"FAULT\"" : "",
                   s.consecutive_failures, s.last_error);
        }
        fflush(stdout);
        next.tv_nsec += period_ms * 1000000L;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
    }
    close(fd);
    return EXIT_SUCCESS;
}
