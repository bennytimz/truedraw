/* TrueDraw Phase B proof: a native QNX 8.0 program built with qcc and run on the QEMU target. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <sys/utsname.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

int main(void)
{
    struct utsname u;
    struct timespec res;

    if (uname(&u) != 0) { perror("uname"); return EXIT_FAILURE; }
    clock_getres(CLOCK_MONOTONIC, &res);

    printf("Hello from TrueDraw on %s %s (%s, %s)\n", u.sysname, u.release, u.machine, u.nodename);
    printf("pid=%d  cpus=%u  CLOCK_MONOTONIC resolution=%ld ns\n",
           getpid(), (unsigned)_syspage_ptr->num_cpu, res.tv_nsec);

    /* A real QNX kernel call: create and destroy a channel (basis of MsgSend/MsgReceive IPC). */
    int chid = ChannelCreate(0);
    if (chid == -1) { perror("ChannelCreate"); return EXIT_FAILURE; }
    printf("ChannelCreate -> chid=%d\n", chid);
    ChannelDestroy(chid);
    return EXIT_SUCCESS;
}
