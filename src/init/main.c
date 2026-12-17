#define _GNU_SOURCE

#include "setup/setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>


/*
 * ------------------------------------------------------------
 * PID 1 signal handling
 * ------------------------------------------------------------
 */

static void handle_signal(int sig)
{
    if (sig == SIGCHLD) {
        while (waitpid(-1, NULL, WNOHANG) > 0) {
        }
    }
}


/*
 * ------------------------------------------------------------
 * Install signal handlers
 * ------------------------------------------------------------
 */

static void setup_signals(void)
{
    struct sigaction sa;

    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    sigaction(SIGCHLD, &sa, NULL);

    /* PID 1 must not terminate on these. */
    signal(SIGTERM, SIG_IGN);
    signal(SIGINT,  SIG_IGN);
    signal(SIGHUP,  SIG_IGN);
}


/*
 * ------------------------------------------------------------
 * Read a line from stdin (canonical mode).
 * ------------------------------------------------------------
 */

static int read_line(char *buffer, size_t size)
{
    if (!buffer || size < 2)
        return -1;

    memset(buffer, 0, size);

    if (fgets(buffer, size, stdin) == NULL)
        return -1;

    buffer[strcspn(buffer, "\r\n")] = '\0';
    return 0;
}


/*
 * ------------------------------------------------------------
 * Validate username
 * ------------------------------------------------------------
 */

static int valid_username(const char *name)
{
    size_t i;

    if (!name || name[0] == '\0')
        return 0;

    if (strlen(name) > 31)
        return 0;

    for (i = 0; name[i] != '\0'; i++) {
        char c = name[i];
        if ((c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '_' || c == '-') {
            continue;
        }
        return 0;
    }

    return 1;
}


/*
 * ------------------------------------------------------------
 * Create a username
 * ------------------------------------------------------------
 */

static int create_username(void)
{
    char username[64];

    printf("\n");
    printf("========================================\n");
    printf("             Create Username\n");
    printf("========================================\n");
    printf("\n");
    fflush(stdout);

    for (;;) {
        printf("Username: ");
        fflush(stdout);

        if (read_line(username, sizeof(username)) < 0) {
            printf("\nERROR: Could not read from console.\n\n");
            return -1;
        }

        if (!valid_username(username)) {
            printf("Invalid username.\n");
            printf("Use letters, numbers, '-' or '_'.\n\n");
            continue;
        }

        printf("\n");
        printf("Creating user '%s'...\n\n", username);
        fflush(stdout);

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork useradd");
            return -1;
        }

        if (pid == 0) {
            execl("/usr/sbin/useradd", "useradd",
                  "-m", "-s", "/bin/sh", username, (char *)NULL);
            perror("exec useradd");
            _exit(127);
        }

        int status;
        if (waitpid(pid, &status, 0) < 0) {
            perror("waitpid useradd");
            return -1;
        }

        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
            printf("User '%s' created successfully.\n\n", username);
            fflush(stdout);
            return 0;
        }

        printf("Could not create user '%s'. Try another username.\n\n",
               username);
    }
}


/*
 * ------------------------------------------------------------
 * Start interactive shell
 * ------------------------------------------------------------
 */

static pid_t start_shell(void)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork shell");
        return -1;
    }

    if (pid == 0) {
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        perror("exec /bin/sh");
        _exit(127);
    }

    printf("[MyOS] Shell started, PID %d\n\n", pid);
    fflush(stdout);
    return pid;
}


/*
 * ------------------------------------------------------------
 * Main
 * ------------------------------------------------------------
 */

int main(void)
{
    printf("\n");
    printf("========================================\n");
    printf("              MyOS Init\n");
    printf("========================================\n");
    printf("\n");
    fflush(stdout);

    setup_signals();

    /*
     * mount_file_systems() also attaches stdin/stdout/stderr
     * to /dev/console (Xen) or /dev/ttyS0 (direct boot).
     */
    mount_file_systems();

    /*
     * Force line-buffered stdio so we see output promptly.
     */
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    /*
     * Bring up dbus, networking, udev, bridge, DNS proxy.
     */
    setup();

    /*
     * Username setup runs on the same console.
     */
    if (create_username() < 0) {
        printf("\n[MyOS] Username setup failed.\n");
        printf("[MyOS] Continuing to shell as root.\n\n");
        fflush(stdout);
    }

    /*
     * Start interactive shell, then loop reaping and respawning.
     */
    pid_t shell_pid = start_shell();
    if (shell_pid < 0) {
        printf("[MyOS] ERROR: Could not start shell.\n");
        printf("[MyOS] Init will remain alive.\n");
        fflush(stdout);
        for (;;) {
            pause();
        }
    }

    for (;;) {
        int status;
        pid_t pid = waitpid(-1, &status, 0);

        if (pid < 0) {
            if (errno == EINTR)
                continue;
            sleep(1);
            continue;
        }

        if (pid == shell_pid) {
            printf("\n[MyOS] Shell exited. Restarting shell...\n\n");
            fflush(stdout);

            shell_pid = start_shell();
            if (shell_pid < 0) {
                printf("[MyOS] Could not restart shell.\n");
                for (;;) {
                    pause();
                }
            }
        }
    }

    return 0;
}
