/* senja-mkgpt - tabel partisi GPT untuk instalasi Senja.
 *
 *   senja-mkgpt DISK BOOT_MB          tabel baru (ISI DISK LAMA HILANG), lihat di bawah
 *   senja-mkgpt --info DISK           daftar partisi + ruang kosong terbesar (tanpa menulis)
 *   senja-mkgpt --add DISK MIN_MB     tambah partisi SENJA_DATA di ruang kosong terbesar
 *                                     (berdampingan dengan Windows); partisi lain tidak diubah
 *
 * Mode tabel baru menghasilkan dua partisi, rata 1 MiB:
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
#include <sys/stat.h>
#include <linux/fs.h>
#include <linux/blkpg.h>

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

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }

static void rd(int fd, void *b, size_t n, uint64_t off)
{
    if (pread(fd, b, n, (off_t)off) != (ssize_t)n) { perror("senja-mkgpt: baca"); exit(1); }
}

/* GPT yang ada: header utama + cadangan dan tabelnya, diperiksa CRC-nya */
typedef struct {
    int fd, ss;
    uint64_t n, first, last, elba, belba;
    uint32_t nent, esz, hsz;
    uint8_t *h, *hb, *tab;
} Gpt;

static int gpt_open(Gpt *g, const char *disk, int rw)
{
    memset(g, 0, sizeof *g);
    g->fd = open(disk, (rw ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (g->fd < 0) { fprintf(stderr, "senja-mkgpt: %s: %s\n", disk, strerror(errno)); exit(1); }
    uint64_t bytes;
    struct stat st;
    if (!fstat(g->fd, &st) && S_ISREG(st.st_mode)) { bytes = st.st_size; g->ss = 512; }   /* berkas citra (uji) */
    else if (ioctl(g->fd, BLKGETSIZE64, &bytes) || ioctl(g->fd, BLKSSZGET, &g->ss)) { perror("senja-mkgpt: ukuran disk"); exit(1); }
    g->n = bytes / g->ss;
    g->h = malloc(g->ss); g->hb = malloc(g->ss);
    rd(g->fd, g->h, g->ss, (uint64_t)g->ss);
    if (memcmp(g->h, "EFI PART", 8)) return -1;                      /* bukan GPT */
    g->hsz = get32(g->h + 12);
    if (g->hsz < 92 || g->hsz > (uint32_t)g->ss) return -2;
    uint8_t *t = calloc(1, g->hsz);
    memcpy(t, g->h, g->hsz); memset(t + 16, 0, 4);
    if (crc32(t, g->hsz) != get32(g->h + 16)) return -2;            /* header utama rusak */
    g->first = get64(g->h + 40); g->last = get64(g->h + 48);
    g->elba = get64(g->h + 72); g->nent = get32(g->h + 80); g->esz = get32(g->h + 84);
    if (g->esz < 128 || g->nent > 4096) return -2;
    size_t tl = (size_t)g->nent * g->esz, tsec = (tl + g->ss - 1) / g->ss;
    g->tab = calloc(tsec, g->ss);
    rd(g->fd, g->tab, tsec * g->ss, g->elba * g->ss);
    if (crc32(g->tab, tl) != get32(g->h + 88)) return -2;
    uint64_t alt = get64(g->h + 32);
    if (alt >= g->n) return -3;
    rd(g->fd, g->hb, g->ss, alt * g->ss);
    if (memcmp(g->hb, "EFI PART", 8)) return -3;                    /* cadangan hilang */
    memcpy(t, g->hb, g->hsz); memset(t + 16, 0, 4);
    if (crc32(t, g->hsz) != get32(g->hb + 16) || get32(g->hb + 88) != get32(g->h + 88)) return -3;
    g->belba = get64(g->hb + 72);
    free(t);
    return 0;
}

static const char *gpt_err(int r)
{
    return r == -1 ? "disk tidak memakai tabel partisi GPT" :
           r == -2 ? "tabel GPT utama rusak (CRC tidak cocok)" : "tabel GPT cadangan rusak atau tidak cocok";
}

/* ruang kosong terbesar, rata 1 MiB -> [*s, *e] */
static uint64_t gpt_free(Gpt *g, uint64_t *s, uint64_t *e)
{
    uint64_t mib = 1048576 / g->ss, best = 0, pos = (g->first + mib - 1) / mib * mib;
    *s = *e = 0;
    for (;;) {
        uint64_t next = g->last + 1;                     /* awal partisi terdekat setelah pos */
        int inside = 0;
        for (uint32_t i = 0; i < g->nent; i++) {
            uint8_t *x = g->tab + (size_t)i * g->esz;
            static const uint8_t z[16];
            if (!memcmp(x, z, 16)) continue;
            uint64_t a = get64(x + 32), b = get64(x + 40);
            if (pos >= a && pos <= b) { pos = (b + 1 + mib - 1) / mib * mib; inside = 1; break; }
            if (a > pos && a < next) next = a;
        }
        if (inside) continue;
        if (pos > g->last) break;
        uint64_t end = (next) / mib * mib;               /* akhir eksklusif, rata MiB */
        if (next == g->last + 1) end = (g->last + 1) / mib * mib;
        if (end > pos && end - pos > best) { best = end - pos; *s = pos; *e = end - 1; }
        pos = next;
        if (pos > g->last) break;
        /* lompati partisi yang dimulai di 'next' pada putaran berikutnya */
    }
    return best;
}

static void type_name(const uint8_t *t, char *o)
{
    static const struct { const char *g, *n; } T[] = {
        { "C12A7328-F81F-11D2-BA4B-00A0C93EC93B", "efi" },
        { "E3C9E316-0B5C-4DB8-817D-F92DF00215AE", "msr" },
        { "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", "basicdata" },
        { "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC", "winrecovery" },
        { "0FC63DAF-8483-4772-8E79-3D69D8477DE4", "linux" },
        { "0657FD6D-A4AB-43C4-84E5-0933C84B4F4F", "swap" },
    };
    uint8_t g[16];
    for (unsigned i = 0; i < sizeof T / sizeof *T; i++) {
        guid(g, T[i].g);
        if (!memcmp(g, t, 16)) { strcpy(o, T[i].n); return; }
    }
    strcpy(o, "lain");
}

static int cmd_info(const char *disk)
{
    Gpt g;
    int r = gpt_open(&g, disk, 0);
    if (r) { printf("error %s\n", gpt_err(r)); return 1; }
    uint64_t mib = 1048576 / g.ss;
    for (uint32_t i = 0; i < g.nent; i++) {
        uint8_t *x = g.tab + (size_t)i * g.esz;
        static const uint8_t z[16];
        if (!memcmp(x, z, 16)) continue;
        char tn[16], nm[40];
        type_name(x, tn);
        int k = 0;
        for (; k < 36 && x[56 + 2 * k]; k++) nm[k] = x[56 + 2 * k] < 128 && x[56 + 2 * k] > 32 ? x[56 + 2 * k] : '_';
        nm[k] = 0;
        uint64_t a = get64(x + 32), b = get64(x + 40);
        printf("part %u %llu %s %s\n", i + 1, (unsigned long long)((b - a + 1) / mib), tn, k ? nm : "-");
    }
    uint64_t s, e, f = gpt_free(&g, &s, &e);
    printf("free %llu\n", (unsigned long long)(f / mib));
    return 0;
}

static int cmd_add(const char *disk, long min_mb)
{
    Gpt g;
    int r = gpt_open(&g, disk, 1);
    if (r) { fprintf(stderr, "senja-mkgpt: %s\n", gpt_err(r)); return 1; }
    uint64_t mib = 1048576 / g.ss, s, e, f = gpt_free(&g, &s, &e);
    if (f / mib < (uint64_t)min_mb) {
        fprintf(stderr, "senja-mkgpt: ruang kosong terbesar %llu MB, butuh minimal %ld MB\n",
                (unsigned long long)(f / mib), min_mb);
        return 1;
    }
    uint32_t slot = g.nent;
    static const uint8_t z[16];
    for (uint32_t i = 0; i < g.nent; i++) if (!memcmp(g.tab + (size_t)i * g.esz, z, 16)) { slot = i; break; }
    if (slot == g.nent) { fprintf(stderr, "senja-mkgpt: tabel GPT penuh\n"); return 1; }
    uint8_t *x = g.tab + (size_t)slot * g.esz;
    memset(x, 0, g.esz);
    guid(x, "0FC63DAF-8483-4772-8E79-3D69D8477DE4");
    rnd(x + 16); put64(x + 32, s); put64(x + 40, e); name16(x + 56, "SENJA_DATA");
    size_t tl = (size_t)g.nent * g.esz, tsec = (tl + g.ss - 1) / g.ss;
    uint32_t tcrc = crc32(g.tab, tl);
    for (int k = 0; k < 2; k++) {
        uint8_t *h = k ? g.hb : g.h;
        put32(h + 88, tcrc);
        put32(h + 16, 0);
        put32(h + 16, crc32(h, g.hsz));
    }
    /* urutan aman: tabel cadangan + header cadangan, lalu tabel utama + header utama */
    wr(g.fd, g.tab, tsec * g.ss, g.belba * g.ss);
    wr(g.fd, g.hb, g.ss, get64(g.h + 32) * g.ss);
    wr(g.fd, g.tab, tsec * g.ss, g.elba * g.ss);
    wr(g.fd, g.h, g.ss, (uint64_t)g.ss);
    if (fsync(g.fd)) { perror("senja-mkgpt: fsync"); return 1; }
    /* beri tahu kernel tanpa membaca ulang seluruh tabel (partisi Windows/ESP boleh sedang dibuka) */
    struct blkpg_partition bp = { .start = (long long)(s * g.ss), .length = (long long)((e - s + 1) * g.ss),
                                  .pno = (int)slot + 1 };
    struct blkpg_ioctl_arg ba = { .op = BLKPG_ADD_PARTITION, .datalen = sizeof bp, .data = &bp };
    struct stat st;
    if (!fstat(g.fd, &st) && !S_ISREG(st.st_mode) && ioctl(g.fd, BLKPG, &ba) && ioctl(g.fd, BLKRRPART, 0))
        fprintf(stderr, "senja-mkgpt: kernel belum melihat partisi baru (%s); mulai ulang lalu coba lagi\n", strerror(errno));
    close(g.fd);
    printf("PART=%u MB=%llu\n", slot + 1, (unsigned long long)((e - s + 1) / mib));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--info")) return cmd_info(argv[2]);
    if (argc == 4 && !strcmp(argv[1], "--add")) return cmd_add(argv[2], atol(argv[3]));
    if (argc != 3 || argv[1][0] == '-') {
        fprintf(stderr, "pakai: senja-mkgpt DISK BOOT_MB | --info DISK | --add DISK MIN_MB\\n");
        return 2;
    }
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
