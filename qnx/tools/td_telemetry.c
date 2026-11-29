/*
 * td_telemetry: read /dev/scale periodically and emit one JSON line per sample on stdout.
 * This is TrueDraw's telemetry line format v1 (consumed later by the read-only bridge).
 *
 *   td_telemetry [-n count] [-p period_ms]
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

int main(int argc, char **argv)
{
    long count = 10, period_ms = 100;
    int c;
    while ((c = getopt(argc, argv, "n:p:")) != -1) {
        switch (c) {
        case 'n': count = strtol(optarg, NULL, 0); break;
        case 'p': period_ms = strtol(optarg, NULL, 0); break;
        default: fprintf(stderr, "usage: %s [-n count] [-p period_ms]\n", argv[0]); return EXIT_FAILURE;
        }
    }
    if (period_ms < 1) period_ms = 1;

    int fd = open(TD_SCALE_PATH, O_RDONLY);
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
