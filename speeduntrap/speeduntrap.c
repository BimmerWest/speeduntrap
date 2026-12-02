/*
 * speeduntrap — Putty/SSH radar + map overlay for NBT iDrive 4.
 * Same detector as speeduntrap (PosReal fused GPS, points.txt, ZBE).
 * No ConnectedDrive, no starter.cfg. Ctrl+C restores HmiMain3D.
 */

#include "speeduntrap.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_sig_seen;

static void on_sig(int sig)
{
    const char first[] = "\n[+++] Ctrl+C — restoring HMI, then leaving.\n";
    const char again[] = "\n[+++] already stopping — wait for the prompt.\n";

    (void)sig;
    if (g_sig_seen) {
        write(STDOUT_FILENO, again, sizeof(again) - 1);
        return;
    }
    g_sig_seen = 1;
    write(STDOUT_FILENO, first, sizeof(first) - 1);
    radar_request_stop();
}

static void sleep_ms(int ms)
{
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static void *stop_watchdog(void *arg)
{
    int i;

    (void)arg;
    while (!radar_should_stop())
        sleep_ms(100);
    printf("radar: watchdog restoring HMI now\n");
    radar_force_restore();
    /* Main may be stuck in popen("WalControl info") / USB seek. HMI is
     * already back; drop the process so Putty returns to the shell. */
    for (i = 0; i < 15; i++) {
        if (!radar_should_stop())
            break;
        sleep_ms(100);
    }
    printf("radar: leaving Putty now\n");
    _exit(0);
    return NULL;
}

int main(void)
{
    pthread_t wd;

    setvbuf(stdout, NULL, _IONBF, 0);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    if (pthread_create(&wd, NULL, stop_watchdog, NULL) == 0)
        pthread_detach(wd);
    return radar_test_run();
}
