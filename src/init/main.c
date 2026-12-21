#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/reboot.h>
#include <errno.h>

#include "setup/setup.h"
#include "service/service.h"

#define CRYPT_BIN      "/sbin/secos-crypt"
#define CRYPT_DIR      "/home"
#define PIN_FILE       "/sys/code/pin.txt"

/* ================= signal handling ================= */

static volatile sig_atomic_t g_shutdown_requested = 0;
static volatile sig_atomic_t g_shutdown_type = 0; /* 0=poweroff, 1=reboot, 2=halt */

static void handle_signal(int sig)
{
    if (sig == SIGCHLD) {
        while (waitpid(-1, NULL, WNOHANG) > 0) { }
    } else if (sig == SIGTERM) {
        g_shutdown_type = 0;
        g_shutdown_requested = 1;
    } else if (sig == SIGINT) {
        g_shutdown_type = 1;
        g_shutdown_requested = 1;
    } else if (sig == SIGUSR1) {
        g_shutdown_type = 2;
        g_shutdown_requested = 1;
    } else if (sig == SIGHUP) {
        g_shutdown_type = 0;
        g_shutdown_requested = 1;
    }
}

static void setup_signals(void)
{
    struct sigaction sa;

    /* SIGCHLD: restart syscalls */
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGCHLD, &sa, NULL);

    /* Shutdown signals: DO NOT set SA_RESTART so waitpid returns EINTR */
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGHUP,  &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
}

/* ================= console helpers ================= */

static int read_line(char *buffer, size_t size)
{
    if (!buffer || size < 2) return -1;
    memset(buffer, 0, size);
    if (fgets(buffer, size, stdin) == NULL) return -1;
    buffer[strcspn(buffer, "\r\n")] = '\0';
    return 0;
}

static int valid_username(const char *name)
{
    if (!name || name[0] == '\0') return 0;
    if (strlen(name) > 31) return 0;
    for (size_t i = 0; name[i]; i++) {
        char c = name[i];
        if ((c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '_' || c == '-') continue;
        return 0;
    }
    return 1;
}

static uint64_t hash_string(const char *str)
{
    uint64_t hash = 14695981039346656037ULL;
    const uint64_t fnv_prime = 1099511628211ULL;
    while (*str) {
        hash ^= (unsigned char)(*str++);
        hash *= fnv_prime;
    }
    return hash;
}

static int run_and_wait(char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return -1; }
    if (pid == 0) {
        execv(argv[0], argv);
        perror(argv[0]);
        _exit(127);
    }
    int status;
    if (waitpid(pid, &status, 0) < 0) { perror("waitpid"); return -1; }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

/* ================= directory scan ================= */

static int dir_has_enc_files(const char *dir_path)
{
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    struct dirent *ent;
    char path[4096];
    int found = 0;

    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir_path, ent->d_name);

        struct stat st;
        if (lstat(path, &st) == -1) continue;
        if (S_ISLNK(st.st_mode)) continue;

        if (S_ISDIR(st.st_mode)) {
            if (dir_has_enc_files(path)) { found = 1; break; }
        } else if (S_ISREG(st.st_mode)) {
            size_t len = strlen(ent->d_name);
            if (len > 4 && strcmp(ent->d_name + len - 4, ".enc") == 0) {
                found = 1;
                break;
            }
        }
    }
    closedir(d);
    return found;
}

/* ================= decrypt /home on boot ================= */

static void decrypt_user_data(void)
{
    if (access(PIN_FILE, R_OK) != 0) {
        printf("[SecOS] No PIN configured yet — skipping decrypt.\n");
        fflush(stdout);
        return;
    }

    if (access(CRYPT_DIR, F_OK) != 0) {
        printf("[SecOS] %s does not exist — skipping decrypt.\n", CRYPT_DIR);
        fflush(stdout);
        return;
    }

    if (!dir_has_enc_files(CRYPT_DIR)) {
        printf("[SecOS] No encrypted files in %s — skipping decrypt.\n", CRYPT_DIR);
        fflush(stdout);
        return;
    }

    printf("\n[SecOS] Encrypted data found in %s.\n", CRYPT_DIR);
    printf("[SecOS] Enter PIN and password to unlock.\n\n");
    fflush(stdout);

    char *argv[] = {
        CRYPT_BIN, "decrypt", CRYPT_DIR, "--remove-source", NULL
    };

    int rc = run_and_wait(argv);
    if (rc != 0) {
        fprintf(stderr, "\n[SecOS] Decryption failed. "
                        "Home directory may remain encrypted.\n");
        fflush(stdout);
    } else {
        printf("\n[SecOS] Home directory decrypted.\n");
        fflush(stdout);
    }
}

/* ================= first-boot setup ================= */

static int create_username(void)
{
    char username[64];

    printf("\n");
    printf("========================================\n");
    printf("             Create User\n");
    printf("========================================\n\n");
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

        printf("\nCreating user '%s'...\n\n", username);
        fflush(stdout);

        char *argv[] = {
            "/usr/sbin/useradd", "useradd",
            "-m", "-s", "/bin/sh", username, NULL
        };

        int rc = run_and_wait(argv);
        if (rc != 0) {
            printf("Could not create user '%s'. Try another username.\n\n",
                   username);
            fflush(stdout);
            continue;
        }

        printf("User '%s' created successfully.\n\n", username);
        fflush(stdout);

        printf("========================================\n");
        printf("       Create PIN for Encryption (max 5)\n");
        printf("========================================\n\n");
        fflush(stdout);

        char pin_buf[64];
        if (read_line(pin_buf, sizeof(pin_buf)) < 0) {
            printf("\nERROR: Could not read from console.\n\n");
            return -1;
        }
        if (pin_buf[0] == '\0' || strlen(pin_buf) > 5) {
            printf("PIN must be 1-5 characters.\n");
            return -1;
        }

        mkdir("/sys", 0555);
        mkdir("/sys/code", 0755);

        FILE *pin_file = fopen(PIN_FILE, "w");
        if (!pin_file) {
            perror("fopen pin.txt");
            return -1;
        }
        fprintf(pin_file, "%llu\n",
                (unsigned long long)hash_string(pin_buf));
        fclose(pin_file);
        chmod(PIN_FILE, 0644);

        printf("PIN created successfully.\n\n");
        fflush(stdout);

        memset(pin_buf, 0, sizeof(pin_buf));
        return 0;
    }
}

/* ================= shell ================= */

static pid_t start_shell(void)
{
    pid_t pid = fork();
    if (pid < 0) { perror("fork shell"); return -1; }
    if (pid == 0) {
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        perror("exec /bin/sh");
        _exit(127);
    }
    printf("[SecOS] Shell started, PID %d\n\n", pid);
    fflush(stdout);
    return pid;
}

static bool file_exists(const char *filename)
{
    FILE *f = fopen(filename, "r");
    if (f) { fclose(f); return true; }
    return false;
}

/* ================= shutdown ================= */

static void do_shutdown(void)
{
    const char *verb;
    int cmd;

    switch (g_shutdown_type) {
        case 1: verb = "reboot"; cmd = RB_AUTOBOOT;    break;
        case 2: verb = "halt";   cmd = RB_HALT_SYSTEM; break;
        default: verb = "poweroff"; cmd = RB_POWER_OFF; break;
    }

    printf("\n[SecOS] Shutdown requested (%s)\n", verb);
    fflush(stdout);

    /* Sync first */
    sync();

    /* Try to exec systemd-shutdown so it becomes PID 1 and runs
     * the encryption hook at /usr/lib/systemd/system-shutdown/. */
    const char *shutdown_paths[] = {
        "/usr/lib/systemd/systemd-shutdown",
        "/lib/systemd/systemd-shutdown",
        NULL
    };

    for (int i = 0; shutdown_paths[i]; i++) {
        if (access(shutdown_paths[i], X_OK) == 0) {
            execl(shutdown_paths[i],
                  "systemd-shutdown", verb, (char *)NULL);
            perror(shutdown_paths[i]);
        }
    }

    /* Fallback: direct reboot syscall (no encryption hook) */
    fprintf(stderr, "[SecOS] systemd-shutdown not available, "
                    "rebooting directly without encryption hook.\n");
    sync();
    reboot(cmd);
    _exit(1);
}

/* ================= main ================= */

int main(void)
{
    printf("\n");
    printf("========================================\n");
    printf("              SecOS Init\n");
    printf("========================================\n\n");
    fflush(stdout);

    setup_signals();
    mount_file_systems();

    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    setup();

    /* ---- First-boot user + PIN setup ---- */
    if (file_exists(PIN_FILE)) {
        printf("User already configured.\n\n");
    } else {
        if (create_username() < 0) {
            printf("\n[SecOS] Username setup failed.\n");
            printf("[SecOS] Continuing to shell as root.\n\n");
            fflush(stdout);
        }
    }

    /* ---- Decrypt /home if encrypted files exist ---- */
    decrypt_user_data();

    /* ---- Interactive shell ---- */
    pid_t shell_pid = start_shell();
    if (shell_pid < 0) {
        printf("[SecOS] ERROR: Could not start shell.\n");
        printf("[SecOS] Init will remain alive.\n");
        fflush(stdout);
        for (;;) pause();
    }

    /* ---- Main loop: reap children, handle shutdown ---- */
    for (;;) {
        if (g_shutdown_requested) {
            do_shutdown();
        }

        int status;
        pid_t pid = waitpid(-1, &status, 0);
        if (pid < 0) {
            if (errno == EINTR) continue;
            sleep(1);
            continue;
        }
        if (pid == shell_pid) {
            printf("\n[SecOS] Shell exited. Restarting...\n\n");
            fflush(stdout);
            shell_pid = start_shell();
            if (shell_pid < 0) for (;;) pause();
        }
    }
    return 0;
}