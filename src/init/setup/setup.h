#ifndef MYOS_SETUP_H
#define MYOS_SETUP_H

#include <sys/types.h>

/*
 * Mounts /proc, /sys, /dev and attaches PID 1 to the
 * kernel console.
 */
void mount_file_systems(void);

/*
 * Bring up the rest of the system:
 *
 *   - dbus
 *   - NetworkManager
 *   - cloudflared DNS proxy (writes /etc/resolv.conf)
 *   - udev
 *   - xenbr0 bridge (10.10.0.1/24)
 *   - IPv4 forwarding
 *
 * mount_file_systems() must already have been called.
 */
void setup(void);

void start_device_manager(void);
void start_networking(void);
void start_dbus(void);
void handle_dns(void);
void enable_forwarding(void);
void setup_xen_bridge(void);

#endif
