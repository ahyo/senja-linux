# Versi upstream yang dipakai. Semua komponen dibangun dari source aslinya.
DISTRO_NAME="Senja Linux"
DISTRO_ID="senja"
DISTRO_VERSION="0.1"

LINUX_VER=6.18.66
LINUX_URL=https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-${LINUX_VER}.tar.xz

MUSL_VER=1.2.6
MUSL_URL=https://musl.libc.org/releases/musl-${MUSL_VER}.tar.gz

BUSYBOX_VER=1.37.0
BUSYBOX_URL=https://busybox.net/downloads/busybox-${BUSYBOX_VER}.tar.bz2

SYSLINUX_VER=6.03
SYSLINUX_URL=https://mirrors.edge.kernel.org/pub/linux/utils/boot/syslinux/syslinux-${SYSLINUX_VER}.tar.xz

TCC_COMMIT=79ba990875c3c316f8cd06672896063e38f40887
TCC_URL=https://repo.or.cz/tinycc.git/snapshot/${TCC_COMMIT}.tar.gz

MAKE_VER=4.4.1
MAKE_URL=https://ftp.gnu.org/gnu/make/make-${MAKE_VER}.tar.gz

LUA_VER=5.4.9
LUA_URL=https://www.lua.org/ftp/lua-${LUA_VER}.tar.gz

MICROPY_VER=1.29.0
MICROPY_URL=https://github.com/micropython/micropython/releases/download/v${MICROPY_VER}/micropython-${MICROPY_VER}.tar.xz

# Firmware GPU (hanya berkas yang diminta driver yang ikut, lihat stage_drivers)
FIRMWARE_TAG=20261124
FIRMWARE_GIT=https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git
# regulatory.db (aturan frekuensi Wi-Fi per negara) tidak ada di linux-firmware
REGDB_VER=2026.09.03
REGDB_URL=https://mirrors.edge.kernel.org/pub/software/network/wireless-regdb/wireless-regdb-${REGDB_VER}.tar.xz
REGDB_SHA256=b22e0901227b820cd1c280abe681a15b773a5103a5e10dc442e94ebb34cbf58d

# QEMU untuk paket portable Windows (build resmi Stefan Weil, GPLv2)
QEMU_WIN_URL=https://qemu.weilnetz.de/w64/qemu-w64-setup-20261202.exe

# Font (SIL Open Font License), diambil dari repo google/fonts lalu di-subset
FONT_UI_URL="https://github.com/google/fonts/raw/main/ofl/inter/Inter%5Bopsz,wght%5D.ttf"
FONT_MONO_URL="https://github.com/google/fonts/raw/main/ofl/jetbrainsmono/JetBrainsMono%5Bwght%5D.ttf"

# Toolchain untuk paket spk (cross-compiler GCC -> x86_64-linux-musl)
BINUTILS_VER=2.47
BINUTILS_URL=https://ftp.gnu.org/gnu/binutils/binutils-${BINUTILS_VER}.tar.xz
GCC_VER=15.3.0
GCC_URL=https://ftp.gnu.org/gnu/gcc/gcc-${GCC_VER}/gcc-${GCC_VER}.tar.xz

# ed25519 (TweetNaCl, public domain) untuk verifikasi tanda tangan repo spk
TWEETNACL_URL=https://tweetnacl.cr.yp.to/20140427/tweetnacl.c
TWEETNACL_H_URL=https://tweetnacl.cr.yp.to/20140427/tweetnacl.h

# Wi-Fi (di ISO dasar: harus bisa tersambung sebelum memasang paket apa pun)
LIBNL_VER=3.12.0
LIBNL_URL=https://github.com/thom311/libnl/releases/download/libnl3_12_0/libnl-${LIBNL_VER}.tar.gz
WPA_VER=2.12.1
WPA_URL=https://w1.fi/releases/wpa_supplicant-${WPA_VER}.tar.gz
HOSTAPD_URL=https://w1.fi/releases/hostapd-${WPA_VER}.tar.gz   # hanya untuk uji (mac80211_hwsim)
IW_VER=6.17
IW_URL=https://www.kernel.org/pub/software/network/iw/iw-${IW_VER}.tar.xz
WIFI_OPENSSL_VER=3.5.10
WIFI_OPENSSL_URL=https://github.com/openssl/openssl/releases/download/openssl-${WIFI_OPENSSL_VER}/openssl-${WIFI_OPENSSL_VER}.tar.gz
