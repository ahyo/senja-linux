# Senja Linux

Distro Linux kecil dan ringan dengan desktop modern buatan sendiri, ditujukan
untuk **coding**. Tidak diturunkan dari distro mana pun: seluruh isi sistem
dibangun dari source upstream.

- Website & download ISO: https://senja-linux.online
- Source: https://github.com/ahyo/senja-linux

| Komponen        | Asal                                   |
|-----------------|----------------------------------------|
| Kernel          | Linux 6.18 LTS (kernel.org), konfigurasi sendiri, tanpa modul |
| libc            | musl 1.2.6                             |
| Userland        | BusyBox 1.37 (statis)                  |
| Desktop         | **Senja Desktop** (`desktop/`, ditulis dari nol dalam C) |
| Tool coding     | TinyCC, GNU make, Lua 5.4, MicroPython |
| Font            | Inter + JetBrains Mono (OFL), di-subset |
| Bootloader      | ISOLINUX (BIOS) + EFI stub kernel (UEFI) |

Seluruh sistem (kernel + root filesystem) dikemas jadi **satu berkas kernel**
dengan initramfs tertanam. Sistem berjalan sepenuhnya dari RAM.

## Senja Desktop

Desktop menggambar langsung ke framebuffer Linux (`/dev/fb0`) dan membaca
input lewat evdev. Tidak memakai X11, Wayland, atau toolkit apa pun. Satu
binary statis ±300 KB berisi:

- **Window manager + compositor**: sudut membulat, bayangan lembut, tombol
  tutup/minimalkan/perbesar, geser & ubah ukuran, minimize ke dock
- **Menu bar** di atas: menu aplikasi, jam, status jaringan/baterai
- **Dock** dengan efek perbesaran, tooltip, dan indikator aplikasi berjalan
- **Pencarian** (Alt+Spasi): aplikasi, berkas, kalkulator, jalankan perintah
- **Pengalih jendela** Alt+Tab
- Aplikasi:
  - **Terminal**: emulator xterm-256color + truecolor, scrollback, alt-screen
  - **Kode**: editor dengan syntax highlighting (C/C++, Python, JS/TS, Go,
    Rust, Lua, Shell, Makefile, Markdown), undo/redo, cari, auto-indent,
    kurung otomatis, toggle komentar, dan **F5 untuk menjalankan** kode
  - **Berkas**: pengelola berkas
  - **Monitor Aktivitas**: grafik CPU, memori, daftar proses
  - **Pengaturan**: mode terang/gelap, 4 wallpaper, dock, zona waktu
- Mode terang & gelap, skala otomatis untuk layar HiDPI
- Touchpad: tap-to-click dan scroll dua jari

Ikon dan wallpaper digambar secara prosedural, jadi tidak ada berkas gambar
sama sekali.

## Struktur

```
Makefile              perintah build dari host
build/Dockerfile      build host (hanya compiler & tool, tidak ikut ke distro)
build/build.sh        seluruh langkah build (fetch, musl, busybox, kernel, iso)
build/versions.sh     versi semua komponen upstream
config/               fragment konfigurasi kernel & BusyBox
rootfs/               berkas konfigurasi sistem (init, jaringan, profil)
desktop/              source Senja Desktop
iso/                  konfigurasi bootloader
```

## Build

Butuh Docker (di macOS bisa memakai colima). Build pertama memakan waktu
cukup lama karena mengompilasi kernel.

```sh
git clone https://github.com/ahyo/senja-linux.git
cd senja-linux
make            # hasil: out/senja-0.1-x86_64.iso (+ -mini.iso)
make run        # coba di QEMU (BIOS)
make run-uefi   # coba di QEMU (UEFI)
make desktop    # build ulang desktop + ISO saja (cepat)
make drivers    # build ulang modul GPU + firmware + ISO
```

Untuk menulis ke flashdisk:

```sh
sudo dd if=out/senja-0.1-x86_64.iso of=/dev/sdX bs=4M conv=fsync
```

ISO bersifat hybrid, jadi bisa di-boot dari CD maupun USB, di mode BIOS
ataupun UEFI.

## Hardware & GPU

`make` menghasilkan dua ISO:

| ISO | Isi | Untuk |
|-----|-----|-------|
| `senja-0.1-x86_64.iso` | sistem + paket driver `/senja/drivers.sqfs` | PC & laptop |
| `senja-0.1-x86_64-mini.iso` | sistem saja | VM & paket portable |

Paket driver berisi modul kernel GPU (i915, xe, amdgpu, radeon, nouveau)
dan **hanya** firmware yang diminta modul itu (diambil dari tag
linux-firmware di `build/versions.sh`, lihat `build/pick-firmware.py`).
Saat boot `rcS` mencari media Senja, memasang paket itu, lalu memuat driver
untuk setiap perangkat PCI/USB yang belum punya driver (`senja-modload`).
Senja Desktop kemudian memakai DRM/KMS dengan page flip + vsync; bila tidak
ada DRM, kembali ke `/dev/fb0`.

`senja-hw` menampilkan hardware dan driver yang dipakai.

## Menyimpan data

Secara bawaan Senja berjalan dalam mode live. Beri label `SENJA_DATA` pada
sebuah partisi (ext2/3/4, FAT, atau exFAT) dan folder rumah `/root` akan
otomatis disimpan di sana setiap boot.

## Batasan saat ini

- Render masih di CPU (tanpa akselerasi 3D), tapi tampil lewat KMS + vsync.
- NVIDIA Turing ke atas (RTX) memakai framebuffer firmware (firmware GSP
  terlalu besar).
- Wi-Fi belum didukung (butuh firmware). Gunakan kabel atau USB tethering.
- Belum ada suara.
- Python yang tersedia adalah MicroPython (subset Python 3).
- Belum ada package manager.

## Lisensi

Kode Senja Desktop dan skrip build: MIT. Komponen upstream mengikuti
lisensinya masing-masing (Linux & BusyBox: GPLv2, musl: MIT, TinyCC: LGPL,
Lua: MIT, MicroPython: MIT, font: SIL OFL).
