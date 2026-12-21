/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include "service.h"

#define SOCKET_PATH "/run/systemd.sock"
#define MAX_SERVICES 32
#define LOGFILE "/var/log/service-manager.log"

/* ------------------------------------------------------------------ */
/* Logging                                                            */
/* ------------------------------------------------------------------ */

static void log_msg(const char *fmt, ...) {
        va_list ap;
        va_start(ap, fmt);

        /* Always show on console so PID 1 bring-up is visible */
        vprintf(fmt, ap);
        printf("\n");
        fflush(stdout);

        /* Also append to the log file if it's writable */
        FILE *f = fopen(LOGFILE, "a");
        if (f) {
                va_end(ap);
                va_start(ap, fmt);
                vfprintf(f, fmt, ap);
                fputc('\n', f);
                fclose(f);
        }
        va_end(ap);
}

/* ------------------------------------------------------------------ */
/* Runtime service tracking                                           */
/* ------------------------------------------------------------------ */

typedef struct ManagedService {
        char  name[64];
        char  path[256];
        pid_t pid;
} ManagedService;

static ManagedService g_services[MAX_SERVICES];
static int g_service_count = 0;

static ManagedService *find_service(const char *name) {
        for (int i = 0; i < g_service_count; i++)
                if (strcmp(g_services[i].name, name) == 0)
                        return &g_services[i];
        return NULL;
}

/* ------------------------------------------------------------------ */
/* Setup                                                              */
/* ------------------------------------------------------------------ */

int setup_service(void) {
        if (mkdir("/etc/systemd/system", 0755) < 0 && errno != EEXIST)
                return -errno;
        if (mkdir("/var/log", 0755) < 0 && errno != EEXIST)
                return -errno;
        return 0;
}

/* ------------------------------------------------------------------ */
/* Start / stop                                                       */
/* ------------------------------------------------------------------ */

static pid_t start_service(const char *name, const char *path) {
        pid_t pid = fork();
        if (pid < 0) {
                log_msg("ERROR: fork() for %s failed: %s", name, strerror(errno));
                return -1;
        }

        if (pid == 0) {
                /* ---- child ---- */
                setsid();
                execl(path, name, (char *) NULL);

                fprintf(stderr, "execl(%s) failed: %s\n", path, strerror(errno));
                _exit(127);
        }

        /* ---- parent ---- */
        ManagedService *svc = find_service(name);
        if (!svc) {
                if (g_service_count >= MAX_SERVICES) {
                        log_msg("ERROR: service table full, refusing %s", name);
                        kill(pid, SIGKILL);
                        return -1;
                }
                svc = &g_services[g_service_count++];
                memset(svc, 0, sizeof(*svc));
                strncpy(svc->name, name, sizeof(svc->name) - 1);
                strncpy(svc->path, path, sizeof(svc->path) - 1);
        }
        svc->pid = pid;

        log_msg("Started %s (%s) pid %d", name, path, (int) pid);
        return pid;
}

static int stop_service(const char *name) {
        ManagedService *svc = find_service(name);
        if (!svc || svc->pid <= 0) {
                log_msg("No running service named '%s'", name);
                return -1;
        }

        log_msg("Stopping %s (pid %d)", name, (int) svc->pid);
        kill(svc->pid, SIGTERM);

        for (int i = 0; i < 20; i++) {
                if (kill(svc->pid, 0) < 0 && errno == ESRCH)
                        break;
                usleep(100000);
        }

        if (kill(svc->pid, 0) == 0)
                kill(svc->pid, SIGKILL);

        log_msg("Stopped %s", name);
        svc->pid = 0;
        return 0;
}

/* ------------------------------------------------------------------ */
/* Command dispatch                                                   */
/* ------------------------------------------------------------------ */

static void handle_command(const char *cmd) {
        char buf[256];
        strncpy(buf, cmd, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';

        char *verb = strtok(buf, " \t\r\n");
        char *name = strtok(NULL, " \t\r\n");

        if (!verb) {
                log_msg("Empty command");
                return;
        }

        if (strcmp(verb, "list") == 0) {
                log_msg("Active services:");
                for (int i = 0; i < g_service_count; i++) {
                        if (g_services[i].pid > 0)
                                log_msg("  %s (%s) pid %d",
                                        g_services[i].name,
                                        g_services[i].path,
                                        (int) g_services[i].pid);
                }
                return;
        }

        if (!name) {
                log_msg("ERROR: '%s' requires a service name", verb);
                return;
        }

        /* Known services: look up by name, fall back to /sbin/<name> */
        ManagedService *svc = find_service(name);
        const char *path = svc ? svc->path : NULL;

        if (!path) {
                static char fallback[256];
                snprintf(fallback, sizeof(fallback), "/sbin/%s", name);
                path = fallback;
        }

        if (strcmp(verb, "start") == 0) {
                start_service(name, path);
        } else if (strcmp(verb, "stop") == 0) {
                stop_service(name);
        } else if (strcmp(verb, "restart") == 0) {
                stop_service(name);
                start_service(name, path);
        } else {
                log_msg("Unknown verb: %s", verb);
        }
}

/* ------------------------------------------------------------------ */
/* Socket service manager                                             */
/* ------------------------------------------------------------------ */

void service(void) {
        int server, client;
        struct sockaddr_un addr;
        char buffer[256];

        signal(SIGCHLD, SIG_IGN);

        /* ---- Auto-start core services at boot ---- */
        log_msg("=== Service manager starting ===");
        start_service("NetworkManager", "/usr/sbin/NetworkManager");
        start_service("log",            "/sbin/log");
        start_service("zombie",         "/sbin/zombie");

}