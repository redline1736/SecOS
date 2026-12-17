#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/types.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "setup.h"

static void attach_console(void)
{
    int fd = open("/dev/console", O_RDWR | O_NOCTTY);
    if (fd < 0) {
        fd = open("/dev/ttyS0", O_RDWR | O_NOCTTY);
    }
    if (fd < 0) {
        perror("attach_console: open");
        return;        // keep inherited fds, but at least log it
    }

    if (dup2(fd, STDIN_FILENO)  < 0) perror("dup2 stdin");
    if (dup2(fd, STDOUT_FILENO) < 0) perror("dup2 stdout");
    if (dup2(fd, STDERR_FILENO) < 0) perror("dup2 stderr");

    if (fd > STDERR_FILENO)
        close(fd);
}


void mount_file_systems(void)
{
    mkdir("/proc", 0555);
    mkdir("/sys", 0555);
    mkdir("/dev", 0755);

    if (mount(
        "proc",
        "/proc",
        "proc",
        0,
        NULL
    ) < 0) {
        perror("mount proc");
    }

    if (mount(
        "sysfs",
        "/sys",
        "sysfs",
        0,
        NULL
    ) < 0) {
        perror("mount sysfs");
    }

    if (mount(
        "devtmpfs",
        "/dev",
        "devtmpfs",
        0,
        NULL
    ) < 0) {
        perror("mount devtmpfs");
    }

    /*
     * After /dev exists, attach PID 1 to the
     * kernel console.
     */
    attach_console();
}


static void daemon_stdin_to_null(void)
{
    int fd = open("/dev/null", O_RDONLY);

    if (fd >= 0) {
        dup2(fd, STDIN_FILENO);

        if (fd != STDIN_FILENO)
            close(fd);
    }
}


void start_device_manager(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        perror("fork udev");
        return;
    }

    if (pid == 0) {

        daemon_stdin_to_null();

        execl(
            "/usr/lib/systemd/systemd-udevd",
            "systemd-udevd",
            "--daemon",
            NULL
        );

        perror("udevd failed");
        _exit(1);
    }
}


void start_networking(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        perror("fork NetworkManager");
        return;
    }

    if (pid == 0) {

        daemon_stdin_to_null();

        execl(
            "/usr/sbin/NetworkManager",
            "NetworkManager",
            NULL
        );

        perror("NetworkManager failed");
        _exit(1);
    }
}


void handle_dns(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        perror("fork cloudflared");
        return;
    }

    if (pid == 0) {

        daemon_stdin_to_null();

        execl(
            "/usr/bin/cloudflared",
            "cloudflared",
            "proxy-dns",
            "--address",
            "127.0.0.1",
            "--port",
            "53",
            "--upstream",
            "https://cloudflare-dns.com/dns-query",
            NULL
        );

        perror("cloudflared failed");
        _exit(1);
    }

    sleep(3);

    int fd = open(
        "/etc/resolv.conf",
        O_WRONLY | O_CREAT | O_TRUNC,
        0644
    );

    if (fd >= 0) {
        dprintf(fd, "nameserver 127.0.0.1\n");
        close(fd);
    }
}


void enable_forwarding(void)
{
    FILE *f = fopen(
        "/proc/sys/net/ipv4/ip_forward",
        "w"
    );

    if (!f) {
        perror("ip_forward");
        return;
    }

    fprintf(f, "1\n");
    fclose(f);
}


void start_dbus(void)
{
    mkdir("/run", 0755);
    mkdir("/run/dbus", 0755);

    pid_t pid = fork();

    if (pid < 0) {
        perror("fork dbus");
        return;
    }

    if (pid == 0) {

        daemon_stdin_to_null();

        execl(
            "/usr/bin/dbus-daemon",
            "dbus-daemon",
            "--system",
            "--fork",
            (char *)NULL
        );

        perror("dbus-daemon failed");
        _exit(127);
    }

    sleep(1);
}


void setup_xen_bridge(void)
{
    system(
        "ip link show xenbr0 >/dev/null 2>&1 || "
        "ip link add xenbr0 type bridge"
    );

    system(
        "ip addr show xenbr0 | grep -q '10.10.0.1/24' || "
        "ip addr add 10.10.0.1/24 dev xenbr0"
    );

    system(
        "ip link set xenbr0 up"
    );
}


void setup(void)
{
    mount_file_systems();

    mkdir("/run", 0755);
    mkdir("/run/dbus", 0755);

    start_dbus();

    sleep(1);

    start_networking();

    enable_forwarding();

    setup_xen_bridge();

    handle_dns();

    start_device_manager();
}