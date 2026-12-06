# Build host saja: hanya menyediakan compiler & tool. Tidak ada satu pun file
# dari image ini yang disalin ke distro (semua dibangun dari source upstream).
FROM --platform=linux/amd64 debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential bc bison flex libelf-dev libssl-dev cpio xz-utils bzip2 \
      curl ca-certificates xorriso mtools dosfstools python3 python3-fonttools \
      unzip zip p7zip-full file rsync gawk texinfo binutils-mingw-w64-x86-64 \
      git kmod squashfs-tools \
      libgmp-dev libmpfr-dev libmpc-dev openssl pkgconf autoconf automake libtool \
      cmake ninja-build meson gettext autopoint xxd zlib1g-dev libffi-dev libssl-dev qemu-utils e2fsprogs \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
