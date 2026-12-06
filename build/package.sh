#!/bin/bash
# Membuat paket rilis: ISO, portable Windows, portable Linux, source.
set -euo pipefail
SRC=/src W=/work OUT=/src/out
. "$SRC/build/versions.sh"
V=$DISTRO_VERSION
R=$OUT/release; rm -rf "$R"; mkdir -p "$R"
FULL=$OUT/senja-$V-x86_64.iso          # + driver GPU & firmware (PC/laptop)
ISO=$OUT/senja-$V-x86_64-mini.iso      # tanpa paket driver: untuk VM & paket portable
cp "$FULL" "$R/senja-linux-$V-x86_64.iso"
cp "$ISO" "$R/senja-linux-$V-x86_64-mini.iso"

# ---------------- Windows: QEMU portable + ISO + launcher
qexe=$W/dl/$(basename "$QEMU_WIN_URL")
[ -s "$qexe" ] || curl -fsSL -o "$qexe" "$QEMU_WIN_URL"
q=$W/qemu-win; rm -rf "$q"; mkdir -p "$q"
7z x -y -o"$q" "$qexe" >/dev/null
P=$W/pkg-win/senja-linux-$V; rm -rf "$W/pkg-win"; mkdir -p "$P/qemu/share"
# binary + DLL yang benar-benar dibutuhkan (dicari rekursif)
need=(qemu-system-x86_64.exe qemu-system-x86_64w.exe)
declare -A seen
queue=("${need[@]}")
while [ ${#queue[@]} -gt 0 ]; do
    f=${queue[0]}; queue=("${queue[@]:1}")
    [ -n "${seen[$f]:-}" ] && continue; seen[$f]=1
    src=$(find "$q" -maxdepth 1 -iname "$f" | head -1)
    [ -n "$src" ] || continue
    cp "$src" "$P/qemu/"
    for d in $(x86_64-w64-mingw32-objdump -p "$src" | awk '/DLL Name:/ {print $3}'); do
        queue+=("$d")
    done
done
for b in bios-256k.bin vgabios-stdvga.bin kvmvapic.bin linuxboot_dma.bin multiboot_dma.bin; do
    cp "$q/share/$b" "$P/qemu/share/" 2>/dev/null || true
done
cp -r "$q/share/keymaps" "$P/qemu/share/" 2>/dev/null || true
cp "$q/COPYING" "$P/qemu/COPYING.txt" 2>/dev/null || true
cp "$ISO" "$P/senja-linux.iso"
cp "$SRC/package/windows/Start-Senja.bat" "$SRC/package/windows/README.txt" "$P/"
sed -i 's/$/\r/' "$P/Start-Senja.bat" "$P/README.txt"
(cd "$W/pkg-win" && rm -f "$R/senja-linux-$V-windows-x64.zip" && zip -qr9 "$R/senja-linux-$V-windows-x64.zip" "senja-linux-$V")
echo "windows: $(du -sh "$P" | cut -f1) uncompressed, $(ls "$P/qemu" | wc -l) files in qemu/"

# ---------------- Linux / macOS
L=$W/pkg-linux/senja-linux-$V; rm -rf "$W/pkg-linux"; mkdir -p "$L"
cp "$ISO" "$L/senja-linux.iso"
cp "$SRC/package/linux/start-senja.sh" "$SRC/package/linux/README.txt" "$L/"
tar -C "$W/pkg-linux" -czf "$R/senja-linux-$V-portable-linux.tar.gz" "senja-linux-$V"

# ---------------- source (kode Senja + tarball upstream yang dipakai)
tar -C "$SRC" --exclude='./out' --exclude='./desktop/build' --exclude='./website' --exclude='./.git' \
    --transform "s,^\.,senja-linux-$V-src," -czf "$R/senja-linux-$V-src.tar.gz" .
mkdir -p "$R/upstream"
for f in "$LINUX_URL" "$MUSL_URL" "$BUSYBOX_URL" "$SYSLINUX_URL" "$MAKE_URL" "$LUA_URL" "$MICROPY_URL"; do
    cp "$W/dl/$(basename "$f")" "$R/upstream/"
done
cp "$W/dl/tcc-$TCC_COMMIT.tar.gz" "$R/upstream/"

(cd "$R" && sha256sum *.iso *.zip *.tar.gz > SHA256SUMS && cd upstream && sha256sum * > SHA256SUMS)
ls -la "$R" "$R/upstream"
