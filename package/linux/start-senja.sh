#!/bin/sh
# Senja Linux - portable launcher for Linux (and macOS)
cd "$(dirname "$0")" || exit 1
ISO=senja-linux.iso
DATA=senja-data.qcow2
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

# -cpu max/host: modern instructions (SSE4.2, AVX2) needed by e.g. Next.js/SWC
ACCEL="-accel tcg -cpu max"
case "$(uname -s)" in
    Linux)  [ -r /dev/kvm ] && [ -w /dev/kvm ] && ACCEL="-accel kvm -cpu host" ;;
    Darwin) [ "$(uname -m)" = x86_64 ] && ACCEL="-accel hvf -accel tcg -cpu max" ;;
esac
[ "$ACCEL" = "-accel tcg -cpu max" ] && echo "Note: no hardware acceleration available, Senja will run a bit slower."

# memory: half of this computer's RAM, between 1 and 4 GB (override: SENJA_RAM=6144)
if [ -n "$SENJA_RAM" ]; then MEM=$SENJA_RAM; else
    case "$(uname -s)" in
        Darwin) host=$(( $(sysctl -n hw.memsize 2>/dev/null || echo 4294967296) / 1048576 )) ;;
        *)      host=$(awk '/MemTotal/ {print int($2 / 1024)}' /proc/meminfo 2>/dev/null) ;;
    esac
    MEM=$(( ${host:-4096} / 2 )); [ $MEM -lt 1024 ] && MEM=1024; [ $MEM -gt 4096 ] && MEM=4096
fi

# web development: forward ports from Senja to this computer (only if they are free here)
in_use() {
    if command -v ss >/dev/null 2>&1; then ss -ltnH 2>/dev/null | awk '{print $4}' | grep -q ":$1\$"
    elif command -v lsof >/dev/null 2>&1; then lsof -nP -iTCP:"$1" -sTCP:LISTEN >/dev/null 2>&1
    else return 1; fi
}
FWD= PORTS=
for p in 3000 5173 8080; do
    in_use $p && continue
    FWD="$FWD,hostfwd=tcp:127.0.0.1:$p-:$p"; PORTS="$PORTS $p"
done

DISK=
[ -f "$DATA" ] && DISK="-drive file=$DATA,if=virtio,format=qcow2"

echo "Senja Linux: ${MEM} MB RAM${DISK:+, files and packages are kept in $DATA}"
[ -n "$PORTS" ] && echo "Web apps running in Senja on port$PORTS: open http://localhost:<port> in your browser."

exec qemu-system-x86_64 -name "Senja Linux" -m "$MEM" -smp 2 $ACCEL \
    -vga std -device qemu-xhci -device usb-tablet \
    -netdev "user,id=n0$FWD" -device virtio-net-pci,netdev=n0,romfile= \
    $DISK -cdrom "$ISO" -boot d "$@"
