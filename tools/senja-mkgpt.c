/* senja-mkgpt - tulis tabel partisi GPT baru untuk instalasi Senja.
 *
 *   senja-mkgpt DISK BOOT_MB
 *
 * ISI DISK LAMA HILANG. Hasilnya dua partisi, rata 1 MiB:
 *   1  partisi sistem EFI (ESP), BOOT_MB MiB  -> diformat FAT32 "SENJA_BOOT"
 *   2  data Linux, sisa disk                  -> diformat ext4 "SENJA_DATA"
 * Ditulis: MBR pelindung, header + tabel GPT utama dan cadangan (CRC32).
 * Setelah itu kernel diminta membaca ulang tabel partisi (BLKRRPART).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fs.h>

static uint32_t crc32(const void *p, size_t n)
{
    const uint8_t *b = p;
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *b++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
    }
    return ~c;
}

/* GUID teks "AABBCCDD-EEFF-GGHH-IIJJ-KKLLMMNNOOPP" -> 16 byte (3 bagian pertama little-endian) */
static void guid(uint8_t *o, const char *s)
{
    static const int ord[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
    uint8_t raw[16];
    for (int i = 0, j = 0; i < 16; j++) {
        if (s[j] == '-') continue;
        sscanf(s + j, "%2hhx", &raw[i++]);
        j++;
    }
    for (int i = 0; i < 16; i++) o[i] = raw[ord[i]];
}

static void rnd(uint8_t *o)                 /* GUID acak versi 4 */
{
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, o, 16) != 16) { perror("urandom"); exit(1); }
    close(fd);
    o[7] = (o[7] & 0x0F) | 0x40;
    o[8] = (o[8] & 0x3F) | 0x80;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = v >> (8 * i); }

static void name16(uint8_t *p, const char *s) { for (int i = 0; s[i] && i < 36; i++) put16(p + 2 * i, (uint8_t)s[i]); }

static void wr(int fd, const void *b, size_t n, uint64_t off)
{
    if (pwrite(fd, b, n, (off_t)off) != (ssize_t)n) { perror("senja-mkgpt: tulis"); exit(1); }
}

int main(int argc, char **argv)
{
    if (argc != 3) { fprintf(stderr, "pakai: senja-mkgpt DISK BOOT_MB\n"); return 2; }
    long boot_mb = atol(argv[2]);
    int fd = open(argv[1], O_RDWR | O_EXCL | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "senja-mkgpt: %s: %s\n", argv[1], strerror(errno)); return 1; }
    uint64_t bytes = 0;
    int ss = 512;
    if (ioctl(fd, BLKGETSIZE64, &bytes) || ioctl(fd, BLKSSZGET, &ss)) { perror("senja-mkgpt: ukuran disk"); return 1; }
    uint64_t n = bytes / ss;                        /* jumlah sektor (LBA) */
    uint64_t mib = 1048576 / ss;
    uint32_t nent = 128, esz = 128;
    uint64_t tsec = (nent * esz + ss - 1) / ss;      /* sektor untuk tabel partisi */
    uint64_t first = mib, last_usable = n - 1 - tsec - 1;
    uint64_t p1s = first, p1e = p1s + boot_mb * mib - 1;
    uint64_t p2s = p1e + 1, p2e = (last_usable + 1) / mib * mib - 1;
    if (boot_mb < 64 || p2e <= p2s + 256 * mib) { fprintf(stderr, "senja-mkgpt: disk terlalu kecil\n"); return 1; }

    /* hapus sisa tabel/boot sector lama: 1 MiB pertama dan terakhir */
    uint8_t *z = calloc(1, 1048576);
    wr(fd, z, 1048576, 0);
    wr(fd, z, 1048576, bytes - 1048576);

    /* tabel partisi */
    uint8_t *tab = calloc(tsec, ss);
    uint8_t *e = tab;
    guid(e, "C12A7328-F81F-11D2-BA4B-00A0C93EC93B");     /* EFI System */
    rnd(e + 16); put64(e + 32, p1s); put64(e + 40, p1e); name16(e + 56, "SENJA_BOOT");
    e += esz;
    guid(e, "0FC63DAF-8483-4772-8E79-3D69D8477DE4");     /* Linux filesystem data */
    rnd(e + 16); put64(e + 32, p2s); put64(e + 40, p2e); name16(e + 56, "SENJA_DATA");
    uint32_t tcrc = crc32(tab, nent * esz);

    /* header utama (LBA 1) dan cadangan (LBA terakhir) */
    uint8_t disk[16];
    rnd(disk);
    uint8_t *h = calloc(1, ss), *hb = calloc(1, ss);
    for (int k = 0; k < 2; k++) {
        uint8_t *x = k ? hb : h;
        memcpy(x, "EFI PART", 8);
        put32(x + 8, 0x00010000);
        put32(x + 12, 92);
        put64(x + 24, k ? n - 1 : 1);                      /* LBA header ini */
        put64(x + 32, k ? 1 : n - 1);                      /* LBA header lainnya */
        put64(x + 40, first);
        put64(x + 48, last_usable);
        memcpy(x + 56, disk, 16);
        put64(x + 72, k ? n - 1 - tsec : 2);               /* awal tabel */
        put32(x + 80, nent);
        put32(x + 84, esz);
        put32(x + 88, tcrc);
        put32(x + 16, crc32(x, 92));
    }

    /* MBR pelindung */
    uint8_t *m = calloc(1, ss);
    uint8_t *pe = m + 446;
    pe[1] = 0; pe[2] = 2; pe[3] = 0;                       /* CHS awal 0/0/2 */
    pe[4] = 0xEE;
    pe[5] = pe[6] = pe[7] = 0xFF;
    put32(pe + 8, 1);
    put32(pe + 12, n - 1 > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)(n - 1));
    m[510] = 0x55; m[511] = 0xAA;

    wr(fd, m, ss, 0);
    wr(fd, h, ss, (uint64_t)ss);
    wr(fd, tab, tsec * ss, 2ull * ss);
    wr(fd, tab, tsec * ss, (n - 1 - tsec) * ss);
    wr(fd, hb, ss, (n - 1) * ss);
    if (fsync(fd)) { perror("senja-mkgpt: fsync"); return 1; }
    if (ioctl(fd, BLKRRPART, 0)) perror("senja-mkgpt: baca ulang tabel partisi");
    close(fd);
    printf("GPT: %s, %llu MiB: SENJA_BOOT %ld MiB + SENJA_DATA %llu MiB\n", argv[1],
           (unsigned long long)(bytes >> 20), boot_mb, (unsigned long long)((p2e - p2s + 1) / mib));
    return 0;
}
