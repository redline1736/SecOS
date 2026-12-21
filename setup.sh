#!/usr/bin/env bash

set -euo pipefail

# ============================================================
#                         SecOS BUILD
# ============================================================
#
# Incremental Xen build.
#
# DOES NOT DELETE an existing Debian rootfs.
#
# Produces:
#
#   SecOS.img
#   SecOS.iso
#
# Boot:
#
#   QEMU
#     |
#     v
#   GRUB
#     |
#     v
#   Xen
#     |
#     +-- Linux kernel
#     +-- initramfs
#     |
#     v
#   /dev/sda
#     |
#     v
#   SecOS.img
#     |
#     v
#   /sbin/init
#     |
#     +-- D-Bus
#     +-- udev
#     +-- NetworkManager
#     +-- cloudflared (if installed)
#     +-- service manager
#     +-- Helios
#     +-- /bin/sh
#
# ============================================================


# ============================================================
# Configuration
# ============================================================

ROOTFS="$PWD/rootfs"
ISO_DIR="$PWD/iso"

IMAGE="$PWD/SecOS.img"
ISO="$PWD/SecOS.iso"

MOUNT_DIR="$PWD/root-mount"

DEBIAN_RELEASE="bookworm"
DEBIAN_MIRROR="http://deb.debian.org/debian"

IMAGE_SIZE="8G"


# ============================================================
# Cleanup
# ============================================================

cleanup()
{
    echo
    echo "=============================================="
    echo "Cleaning temporary mounts..."
    echo "=============================================="
    echo

    # --------------------------------------------------------
    # Filesystem image
    # --------------------------------------------------------

    if mountpoint -q "$MOUNT_DIR" 2>/dev/null; then

        echo "Syncing filesystem image..."

        sync || true

        echo "Unmounting filesystem image..."

        if umount "$MOUNT_DIR"; then
            echo "Filesystem image unmounted."
        else
            echo "WARNING: Could not unmount $MOUNT_DIR"
        fi

    fi


    # --------------------------------------------------------
    # rootfs /run
    # --------------------------------------------------------

    if mountpoint -q "$ROOTFS/run" 2>/dev/null; then

        echo "Unmounting rootfs/run..."

        umount -R "$ROOTFS/run" 2>/dev/null || true

    fi


    # --------------------------------------------------------
    # rootfs /sys
    # --------------------------------------------------------

    if mountpoint -q "$ROOTFS/sys" 2>/dev/null; then

        echo "Unmounting rootfs/sys..."

        umount -R "$ROOTFS/sys" 2>/dev/null || true

    fi


    # --------------------------------------------------------
    # rootfs /proc
    # --------------------------------------------------------

    if mountpoint -q "$ROOTFS/proc" 2>/dev/null; then

        echo "Unmounting rootfs/proc..."

        umount "$ROOTFS/proc" 2>/dev/null || true

    fi


    # --------------------------------------------------------
    # rootfs /dev
    # --------------------------------------------------------

    if mountpoint -q "$ROOTFS/dev" 2>/dev/null; then

        echo "Unmounting rootfs/dev..."

        umount -R "$ROOTFS/dev" 2>/dev/null || true

    fi

}


trap cleanup EXIT INT TERM


# ============================================================
# Root check
# ============================================================

if [ "$(id -u)" -ne 0 ]; then

    echo
    echo "ERROR: setup.sh must run as root."
    echo
    echo "Run:"
    echo
    echo "    sudo ./setup.sh"
    echo

    exit 1

fi


# ============================================================
# Architecture
# ============================================================

ARCH="$(dpkg --print-architecture)"

if [ "$ARCH" != "amd64" ]; then

    echo
    echo "ERROR: SecOS requires amd64."
    echo "Detected architecture: $ARCH"
    echo

    exit 1

fi


# ============================================================
# Header
# ============================================================

echo
echo "=============================================="
echo "              SecOS Build"
echo "=============================================="
echo
echo "Architecture : $ARCH"
echo "Debian       : $DEBIAN_RELEASE"
echo "Rootfs       : $ROOTFS"
echo "Image        : $IMAGE"
echo "ISO          : $ISO"
echo


# ============================================================
# 1. Host dependencies
# ============================================================

echo
echo "[1/13] Installing build dependencies..."
echo


apt-get update


DEBIAN_FRONTEND=noninteractive apt-get install -y \
    debootstrap \
    gcc \
    build-essential \
    grub-pc-bin \
    grub-efi-amd64-bin \
    grub-xen-host \
    grub-xen-bin \
    xorriso \
    squashfs-tools \
    e2fsprogs \
    qemu-system-x86 \
    mtools \
    libx11-dev \ 
    xorg


# ============================================================
# 2. Existing rootfs
# ============================================================

echo
echo "[2/13] Checking existing rootfs..."
echo


mkdir -p "$ROOTFS"


if [ -f "$ROOTFS/etc/debian_version" ]; then

    echo
    echo "Existing Debian rootfs found."
    echo "Keeping existing rootfs."
    echo

else

    echo
    echo "No Debian rootfs found."
    echo "Creating Debian Bookworm rootfs..."
    echo

    debootstrap \
        --arch=amd64 \
        "$DEBIAN_RELEASE" \
        "$ROOTFS" \
        "$DEBIAN_MIRROR"

fi


# ============================================================
# 3. Prepare chroot
# ============================================================

echo
echo "[3/13] Preparing Debian chroot..."
echo


mkdir -p \
    "$ROOTFS/dev" \
    "$ROOTFS/proc" \
    "$ROOTFS/sys" \
    "$ROOTFS/run"


# ------------------------------------------------------------
# DNS
# ------------------------------------------------------------

if [ -f /etc/resolv.conf ]; then

    cp -L \
        /etc/resolv.conf \
        "$ROOTFS/etc/resolv.conf"

fi


# ------------------------------------------------------------
# /dev
# ------------------------------------------------------------

if ! mountpoint -q "$ROOTFS/dev"; then

    mount --rbind \
        /dev \
        "$ROOTFS/dev"

    mount --make-rslave \
        "$ROOTFS/dev"

fi


# ------------------------------------------------------------
# /proc
# ------------------------------------------------------------

if ! mountpoint -q "$ROOTFS/proc"; then

    mount -t proc \
        proc \
        "$ROOTFS/proc"

fi


# ------------------------------------------------------------
# /sys
# ------------------------------------------------------------

if ! mountpoint -q "$ROOTFS/sys"; then

    mount --rbind \
        /sys \
        "$ROOTFS/sys"

    mount --make-rslave \
        "$ROOTFS/sys"

fi


# ------------------------------------------------------------
# /run
# ------------------------------------------------------------

if ! mountpoint -q "$ROOTFS/run"; then

    mount --rbind \
        /run \
        "$ROOTFS/run"

    mount --make-rslave \
        "$ROOTFS/run"

fi


# ============================================================
# 4. Install/update Debian packages
# ============================================================

echo
echo "[4/13] Installing/updating Debian packages..."
echo


chroot "$ROOTFS" /bin/bash <<'CHROOT_EOF'

set -e

export DEBIAN_FRONTEND=noninteractive


# ------------------------------------------------------------
# Prevent services from starting inside chroot
# ------------------------------------------------------------

cat > /usr/sbin/policy-rc.d <<'POLICY_EOF'
#!/bin/sh
exit 101
POLICY_EOF

chmod 0755 /usr/sbin/policy-rc.d


# ------------------------------------------------------------
# Update package lists
# ------------------------------------------------------------

apt-get update


# ------------------------------------------------------------
# Install packages
# ------------------------------------------------------------

apt-get install -y \
    linux-image-amd64 \
    initramfs-tools \
    gcc \
    build-essential \
    xen-hypervisor-4.17-amd64 \
    xen-utils-4.17 \
    xenstore-utils \
    network-manager \
    dbus \
    udev \
    firefox-esr \
    git \
    vim \
    nano \
    python3 \
    curl \
    wget \
    net-tools \
    iproute2 \
    iputils-ping \
    dnsutils \
    sudo \
    passwd \
    login \
    nftables \
    dnsmasq \
    libcurl4-openssl-dev


# ------------------------------------------------------------
# Basic configuration
# ------------------------------------------------------------

echo "SecOS" > /etc/hostname


cat > /etc/hosts <<'HOSTS_EOF'
137.0.0.1 localhost
137.0.1.1 SecOS

::1 localhost ip6-localhost ip6-loopback
HOSTS_EOF


# ------------------------------------------------------------
# Xen directories
# ------------------------------------------------------------

mkdir -p \
    /etc/xen \
    /var/lib/xen/images


# ------------------------------------------------------------
# Initramfs modules
# ------------------------------------------------------------

cat > /etc/initramfs-tools/modules <<'MODULES_EOF'

# Xen block device
xen_blkfront

# Xen networking
xen_netfront

# Standard PC storage
ata_piix
ahci
sd_mod

# VirtIO
virtio
virtio_pci
virtio_blk

# Root filesystem
ext4

MODULES_EOF


# ------------------------------------------------------------
# Use most hardware modules
# ------------------------------------------------------------

if [ -f /etc/initramfs-tools/initramfs.conf ]; then

    sed -i \
        's/^MODULES=.*/MODULES=most/' \
        /etc/initramfs-tools/initramfs.conf

fi


# ------------------------------------------------------------
# Rebuild initramfs
# ------------------------------------------------------------

if ls /lib/modules/* >/dev/null 2>&1; then

    update-initramfs \
        -u \
        -k all || true

fi


apt-get clean

CHROOT_EOF


# ============================================================
# Unmount runtime filesystems
# ============================================================

echo
echo "=============================================="
echo "Unmounting temporary chroot filesystems..."
echo "=============================================="
echo


if mountpoint -q "$ROOTFS/run"; then
    umount -R "$ROOTFS/run"
fi


if mountpoint -q "$ROOTFS/sys"; then
    umount -R "$ROOTFS/sys"
fi


if mountpoint -q "$ROOTFS/proc"; then
    umount "$ROOTFS/proc"
fi


if mountpoint -q "$ROOTFS/dev"; then
    umount -R "$ROOTFS/dev"
fi


echo
echo "Runtime filesystems unmounted."
echo


# ============================================================
# 5. Copy current SecOS source
# ============================================================

echo
echo "[5/13] Copying SecOS source into Debian rootfs..."
echo


rm -rf "$ROOTFS/tmp/SecOS-src"


mkdir -p "$ROOTFS/tmp/SecOS-src"


cp -a \
    "$PWD/src" \
    "$ROOTFS/tmp/SecOS-src/"


# ============================================================
# 6. Compile SecOS init
# ============================================================

echo
echo "[6/13] Compiling SecOS init..."
echo


chroot "$ROOTFS" /bin/bash <<'CHROOT_EOF'

set -e

cd /tmp/SecOS-src


gcc \
    -O2 \
    src/init/main.c \
    src/init/setup/setup.c \
    src/init/service/service.c \
    -o /sbin/init \
    -lpthread


chmod 0755 /sbin/init

chmod 0755 sys/code/pin.txt

CHROOT_EOF


if [ ! -x "$ROOTFS/sbin/init" ]; then

    echo
    echo "ERROR: /sbin/init was not created."
    echo

    exit 1

fi


echo
echo "SecOS init installed:"
ls -lh "$ROOTFS/sbin/init"


# ============================================================
# 7. Compile Helios
# ============================================================

echo
echo "[7/13] Compiling Helios..."
echo


chroot "$ROOTFS" /bin/bash <<'CHROOT_EOF'

set -e

cd /tmp/SecOS-src


gcc \
    -Wall \
    -Wextra \
    -O2 \
    src/helios/main.c \
    -o /sbin/helios


chmod 0755 /sbin/helios

CHROOT_EOF


if [ ! -x "$ROOTFS/sbin/helios" ]; then

    echo
    echo "ERROR: /sbin/helios was not created."
    echo

    exit 1

fi


echo
echo "Helios installed:"
ls -lh "$ROOTFS/sbin/helios"

# ==============================================================
# 8. Setup Windowing 
# ==============================================================
chroot "$ROOTFS" /bin/bash <<'CHROOT_EOF'


cp Graphics /usr/include/sys/

set -e 

cd /tmp/SecoS-src

gcc -Wall \
    -Wextra \
    -O2 \
    src/gui/main.c
    -o sbin/desktop

    chmod 0755 /sbin/desktop

CHROOT_EOF  

if [ ! -x "$ROOTFS/sbin/desktop" ]; then

    echo
    echo "ERROR: /sbin/desktop was not created."
    echo

    exit 1

fi


echo
echo "desktop installed:"
ls -lh "$ROOTFS/sbin/desktop"

# ============================================================
# 8. Rebuild initramfs
# ============================================================

echo
echo "[8/13] Rebuilding initramfs..."
echo


# ------------------------------------------------------------
# Mount filesystems required by chroot
# ------------------------------------------------------------

mount --rbind /dev "$ROOTFS/dev"
mount --make-rslave "$ROOTFS/dev"


mount -t proc \
    proc \
    "$ROOTFS/proc"


mount --rbind /sys "$ROOTFS/sys"
mount --make-rslave "$ROOTFS/sys"


mount --rbind /run "$ROOTFS/run"
mount --make-rslave "$ROOTFS/run"


# ------------------------------------------------------------
# Rebuild
# ------------------------------------------------------------

chroot "$ROOTFS" /bin/bash <<'CHROOT_EOF'

set -e

export DEBIAN_FRONTEND=noninteractive


if ls /lib/modules/* >/dev/null 2>&1; then

    for kernel_dir in /lib/modules/*; do

        if [ -d "$kernel_dir" ]; then

            VERSION="$(basename "$kernel_dir")"

            echo
            echo "Updating initramfs for:"
            echo "  $VERSION"
            echo

            update-initramfs \
                -u \
                -k "$VERSION"

        fi

    done

fi

CHROOT_EOF


# ------------------------------------------------------------
# Unmount again
# ------------------------------------------------------------

if mountpoint -q "$ROOTFS/run"; then
    umount -R "$ROOTFS/run"
fi


if mountpoint -q "$ROOTFS/sys"; then
    umount -R "$ROOTFS/sys"
fi


if mountpoint -q "$ROOTFS/proc"; then
    umount "$ROOTFS/proc"
fi


if mountpoint -q "$ROOTFS/dev"; then
    umount -R "$ROOTFS/dev"
fi


# ============================================================
# 9. Locate Xen / kernel / initramfs
# ============================================================

echo
echo "[9/13] Preparing Xen boot files..."
echo


XEN_FILE="$(
    find "$ROOTFS/boot" \
        -maxdepth 1 \
        -type f \
        -name 'xen-*.gz' \
        | sort \
        | tail -n 1
)"


KERNEL_FILE="$(
    find "$ROOTFS/boot" \
        -maxdepth 1 \
        -type f \
        -name 'vmlinuz-*' \
        | sort \
        | tail -n 1
)"


INITRD_FILE="$(
    find "$ROOTFS/boot" \
        -maxdepth 1 \
        -type f \
        -name 'initrd.img-*' \
        | sort \
        | tail -n 1
)"


# ------------------------------------------------------------
# Verify Xen
# ------------------------------------------------------------

if [ -z "$XEN_FILE" ]; then

    echo
    echo "ERROR: Xen hypervisor was not found."
    echo

    find "$ROOTFS/boot" \
        -maxdepth 1 \
        -type f \
        -print

    exit 1

fi


# ------------------------------------------------------------
# Verify kernel
# ------------------------------------------------------------

if [ -z "$KERNEL_FILE" ]; then

    echo
    echo "ERROR: Linux kernel was not found."
    echo

    exit 1

fi


# ------------------------------------------------------------
# Verify initramfs
# ------------------------------------------------------------

if [ -z "$INITRD_FILE" ]; then

    echo
    echo "ERROR: initramfs was not found."
    echo

    exit 1

fi


echo
echo "Xen       : $XEN_FILE"
echo "Kernel    : $KERNEL_FILE"
echo "Initramfs : $INITRD_FILE"
echo


# ============================================================
# 10. Create filesystem image
# ============================================================

echo
echo "[10/13] Creating SecOS filesystem image..."
echo


rm -f "$IMAGE"


echo "Creating $IMAGE..."


truncate \
    -s "$IMAGE_SIZE" \
    "$IMAGE"


mkfs.ext4 \
    -F \
    "$IMAGE"


mkdir -p "$MOUNT_DIR"


mount \
    -o loop \
    "$IMAGE" \
    "$MOUNT_DIR"


echo
echo "Copying SecOS root filesystem..."
echo


# ------------------------------------------------------------
# Copy rootfs with tar.
#
# Runtime mounts are explicitly excluded.
# ------------------------------------------------------------

tar \
    -C "$ROOTFS" \
    --exclude='./dev/*' \
    --exclude='./proc/*' \
    --exclude='./sys/*' \
    --exclude='./run/*' \
    -cf - . \
    | tar \
        -C "$MOUNT_DIR" \
        -xf -


# ------------------------------------------------------------
# Ensure runtime directories exist
# ------------------------------------------------------------

mkdir -p \
    "$MOUNT_DIR/dev" \
    "$MOUNT_DIR/proc" \
    "$MOUNT_DIR/sys" \
    "$MOUNT_DIR/run"


echo
echo "Root filesystem copied."
echo


# ------------------------------------------------------------
# Sync
# ------------------------------------------------------------

echo "Syncing filesystem..."


sync


echo "Filesystem sync complete."


# ------------------------------------------------------------
# Unmount
# ------------------------------------------------------------

echo
echo "Unmounting filesystem image..."


if umount "$MOUNT_DIR"; then

    echo "Filesystem image unmounted."

else

    echo
    echo "ERROR: Could not unmount filesystem image."
    echo
    echo "Mount information:"
    mount | grep "$MOUNT_DIR" || true
    echo

    exit 1

fi


rmdir "$MOUNT_DIR" 2>/dev/null || true


# ============================================================
# 11. Prepare ISO
# ============================================================

echo
echo "[11/13] Preparing ISO..."
echo


rm -rf "$ISO_DIR"


mkdir -p \
    "$ISO_DIR/boot/grub"


# ------------------------------------------------------------
# Xen
# ------------------------------------------------------------

cp \
    "$XEN_FILE" \
    "$ISO_DIR/boot/xen.gz"


# ------------------------------------------------------------
# Linux kernel
# ------------------------------------------------------------

cp \
    "$KERNEL_FILE" \
    "$ISO_DIR/boot/vmlinuz"


# ------------------------------------------------------------
# initramfs
# ------------------------------------------------------------

cp \
    "$INITRD_FILE" \
    "$ISO_DIR/boot/initrd.img"


# ============================================================
# GRUB configuration
# ============================================================

cat > "$ISO_DIR/boot/grub/grub.cfg" <<'GRUB_EOF'

set timeout=5
set default=0


menuentry "SecOS Xen" {

    multiboot2 /boot/xen.gz \
        dom0_mem=2048M \
        dom0_max_vcpus=2 \
        console=com1,vga

    module2 /boot/vmlinuz \
        console=hvc0 \
        root=/dev/sda \
        rootwait \
        rw \
        init=/sbin/init

    module2 /boot/initrd.img
}

GRUB_EOF


echo
echo "=============================================="
echo "GRUB configuration"
echo "=============================================="
echo


cat "$ISO_DIR/boot/grub/grub.cfg"


# ============================================================
# 13. Build ISO
# ============================================================

echo
echo "[13/13] Building SecOS ISO..."
echo


rm -f "$ISO"


grub-mkrescue \
    -o "$ISO" \
    "$ISO_DIR"


# ============================================================
# Final cleanup
# ============================================================

echo
echo "Final cleanup..."
echo


if mountpoint -q "$MOUNT_DIR" 2>/dev/null; then

    echo "Filesystem image is still mounted."

    sync

    if ! umount "$MOUNT_DIR"; then

        echo
        echo "WARNING: Could not unmount $MOUNT_DIR"
        echo

    fi

fi


if mountpoint -q "$ROOTFS/run" 2>/dev/null; then
    umount -R "$ROOTFS/run" || true
fi


if mountpoint -q "$ROOTFS/sys" 2>/dev/null; then
    umount -R "$ROOTFS/sys" || true
fi


if mountpoint -q "$ROOTFS/proc" 2>/dev/null; then
    umount "$ROOTFS/proc" || true
fi


if mountpoint -q "$ROOTFS/dev" 2>/dev/null; then
    umount -R "$ROOTFS/dev" || true
fi


# ============================================================
# Verify output
# ============================================================

echo
echo "=============================================="
echo "             SecOS BUILD COMPLETE"
echo "=============================================="
echo


if [ ! -f "$IMAGE" ]; then

    echo
    echo "ERROR: SecOS.img was not created."
    echo

    exit 1

fi


if [ ! -f "$ISO" ]; then

    echo
    echo "ERROR: SecOS.iso was not created."
    echo

    exit 1

fi


echo "Root filesystem:"
echo "  $ROOTFS"
echo


echo "Disk image:"
echo "  $IMAGE"

ls -lh "$IMAGE"

echo


echo "ISO:"
echo "  $ISO"

ls -lh "$ISO"


echo
echo "=============================================="
echo "QEMU TEST"
echo "=============================================="
echo


echo "sudo qemu-system-x86_64 \
    -m 4096 \
    -smp 2 \
    -cdrom  ./SecOS.iso \
    -drive file=./SecOS.img,format=raw,if=ide \
    -boot d
"


echo
echo "Build finished successfully."
echo