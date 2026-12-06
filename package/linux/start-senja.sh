#!/bin/sh
# Senja Linux - portable launcher for Linux (and macOS)
cd "$(dirname "$0")" || exit 1
ISO=senja-linux.iso
[ -f "$ISO" ] || { echo "Cannot find $ISO next to this script."; exit 1; }

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
    echo "Senja needs QEMU (a small virtual machine). Installing it now..."
    if   command -v apt-get >/dev/null 2>&1; then sudo apt-get install -y qemu-system-x86
    elif command -v dnf     >/dev/null 2>&1; then sudo dnf install -y qemu-system-x86
    elif command -v pacman  >/dev/null 2>&1; then sudo pacman -S --needed --noconfirm qemu-system-x86 qemu-ui-gtk
    elif command -v zypper  >/dev/null 2>&1; then sudo zypper install -y qemu-x86
    elif command -v brew    >/dev/null 2>&1; then brew install qemu
    else echo "Please install QEMU with your package manager, then run this again."; exit 1
    fi
fi

ACCEL="-accel tcg"
case "$(uname -s)" in
    Linux)  [ -r /dev/kvm ] && [ -w /dev/kvm ] && ACCEL="-accel kvm -cpu host" ;;
    Darwin) [ "$(uname -m)" = x86_64 ] && ACCEL="-accel hvf -accel tcg" ;;
esac
[ "$ACCEL" = "-accel tcg" ] && echo "Note: no hardware acceleration available, Senja will run a bit slower."

exec qemu-system-x86_64 -name "Senja Linux" -m 1024 -smp 2 $ACCEL \
    -vga std -device qemu-xhci -device usb-tablet \
    -netdev user,id=n0 -device virtio-net-pci,netdev=n0,romfile= \
    -cdrom "$ISO" -boot d "$@"
