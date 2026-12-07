/* senja-efiboot - atur menu boot UEFI (variabel Boot####, BootOrder, BootNext).
 *
 *   senja-efiboot list                          daftar entri boot
 *   senja-efiboot add DISK PART PATH LABEL [--first]
 *                                               tambah/perbarui entri, mis.
 *                                               add /dev/nvme0n1 1 '\EFI\senja\senja.efi' 'Senja Linux'
 *   senja-efiboot find windows|LABEL            nomor entri (Windows Boot Manager / label)
 *   senja-efiboot next NUM|windows|LABEL        boot berikutnya saja ke entri itu (BootNext)
 *   senja-efiboot first NUM                     jadikan entri pertama di BootOrder
 *   senja-efiboot delete NUM                    hapus entri
 *
 * Bekerja lewat efivarfs (/sys/firmware/efi/efivars). Hanya PC yang menyala dalam mode UEFI.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fs.h>

#define VARS "/sys/firmware/efi/efivars"
#define GUID "8be4df61-93ca-11d2-aa0d-00e098032b8c"
#define ATTR 7u                              /* NON_VOLATILE | BOOTSERVICE | RUNTIME */

static void die(const char *m) { fprintf(stderr, "senja-efiboot: %s\n", m); exit(1); }

/* --- efivarfs ------------------------------------------------------------- */
static uint8_t *var_read(const char *name, size_t *len)
{
    char p[256];
    snprintf(p, sizeof p, VARS "/%s-" GUID, name);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return NULL;
    uint8_t buf[65536];
    ssize_t n = read(fd, buf, sizeof buf);
    close(fd);
    if (n < 4) return NULL;
    uint8_t *d = malloc(n - 4 + 1);
    memcpy(d, buf + 4, n - 4);
    *len = n - 4;
    return d;
}

static void mutable(const char *p)          /* efivarfs menandai variabel immutable */
{
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    int fl;
    if (!ioctl(fd, FS_IOC_GETFLAGS, &fl) && (fl & FS_IMMUTABLE_FL)) {
        fl &= ~FS_IMMUTABLE_FL;
        ioctl(fd, FS_IOC_SETFLAGS, &fl);
    }
    close(fd);
}

static void var_write(const char *name, const uint8_t *d, size_t len)
{
    char p[256];
    snprintf(p, sizeof p, VARS "/%s-" GUID, name);
    mutable(p);
    uint8_t *b = malloc(len + 4);
    uint32_t a = ATTR;
    memcpy(b, &a, 4);
    memcpy(b + 4, d, len);
    int fd = open(p, O_WRONLY | O_CREAT, 0644);
    if (fd < 0 || write(fd, b, len + 4) != (ssize_t)(len + 4)) {
        fprintf(stderr, "senja-efiboot: menulis %s: %s\n", name, strerror(errno));
        exit(1);
    }
    close(fd);
    free(b);
}

static void var_delete(const char *name)
{
    char p[256];
    snprintf(p, sizeof p, VARS "/%s-" GUID, name);
    mutable(p);
    if (unlink(p) && errno != ENOENT) die("gagal menghapus variabel");
}

/* --- entri boot -------------------------------------------------------------- */
typedef struct { int num, active, hasg; char label[128], path[256], part[64]; uint8_t guid[16]; } Entry;
static Entry ents[256];
static int nent;

static void ucs2_ascii(char *o, size_t on, const uint8_t *s, size_t max)
{
    size_t i = 0;
    for (; i + 1 < on && 2 * i + 1 < max; i++) {
        uint16_t c = s[2 * i] | s[2 * i + 1] << 8;
        if (!c) break;
        o[i] = c < 128 ? (char)c : '?';
    }
    o[i] = 0;
}

static void parse(int num, const uint8_t *d, size_t len)
{
    if (len < 6 || nent >= 256) return;
    Entry *e = &ents[nent++];
    memset(e, 0, sizeof *e);
    e->num = num;
    e->active = d[0] & 1;
    uint16_t fpl = d[4] | d[5] << 8;
    size_t i = 6;
    ucs2_ascii(e->label, sizeof e->label, d + i, len - i);
    while (i + 1 < len && (d[i] | d[i + 1])) i += 2;
    i += 2;
    size_t end = i + fpl < len ? i + fpl : len;
    while (i + 4 <= end) {                      /* daftar device path */
        uint8_t t = d[i], st = d[i + 1];
        uint16_t l = d[i + 2] | d[i + 3] << 8;
        if (l < 4 || i + l > end) break;
        if (t == 4 && st == 1 && l >= 42) {     /* HD(...) */
            uint32_t pn; memcpy(&pn, d + i + 4, 4);
            const uint8_t *g = d + i + 24;
            snprintf(e->part, sizeof e->part, "HD(%u,%02x%02x%02x%02x-...)", pn, g[3], g[2], g[1], g[0]);
            if (d[i + 40] == 2 && d[i + 41] == 2) { memcpy(e->guid, g, 16); e->hasg = 1; }   /* GPT */
        } else if (t == 4 && st == 4) {         /* \EFI\...\x.efi */
            ucs2_ascii(e->path, sizeof e->path, d + i + 4, l - 4);
        }
        if (t == 0x7F && st == 0xFF) break;
        i += l;
    }
}

static void load(void)
{
    DIR *dir = opendir(VARS);
    if (!dir) die("efivarfs tidak tersedia (PC tidak menyala dalam mode UEFI?)");
    struct dirent *de;
    while ((de = readdir(dir))) {
        unsigned num;
        char rest[64];
        if (strlen(de->d_name) != 8 + 1 + 36 || strncmp(de->d_name, "Boot", 4)) continue;
        if (sscanf(de->d_name, "Boot%4X-%40s", &num, rest) != 2 || strcasecmp(rest, GUID)) continue;
        if (!isxdigit((unsigned char)de->d_name[4]) || !isxdigit((unsigned char)de->d_name[7])) continue;
        char nm[16];
        snprintf(nm, sizeof nm, "Boot%04X", num);
        size_t len;
        uint8_t *d = var_read(nm, &len);
        if (d) { parse(num, d, len); free(d); }
    }
    closedir(dir);
}

static uint16_t *order(size_t *n)
{
    size_t len = 0;
    uint16_t *o = (uint16_t *)var_read("BootOrder", &len);
    *n = o ? len / 2 : 0;
    return o;
}

/* masih adakah partisi GPT dengan GUID ini di salah satu disk? (entri lama milik Windows
 * yang disknya sudah dihapus/dicabut tidak dianggap) */
static int part_exists(const uint8_t *want)
{
    DIR *dir = opendir("/sys/block");
    if (!dir) return 1;
    struct dirent *de;
    int found = 0;
    while (!found && (de = readdir(dir))) {
        const char *n = de->d_name;
        if (n[0] == '.' || !strncmp(n, "loop", 4) || !strncmp(n, "ram", 3) || !strncmp(n, "zram", 4) ||
            !strncmp(n, "sr", 2)) continue;
        char p[300];
        snprintf(p, sizeof p, "/dev/%s", n);
        int fd = open(p, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        int ss = 512;
        if (ioctl(fd, BLKSSZGET, &ss) || ss < 512 || ss > 4096) ss = 512;
        uint8_t h[4096];
        if (pread(fd, h, ss, ss) == ss && !memcmp(h, "EFI PART", 8)) {
            uint64_t lba; uint32_t cnt, esz;
            memcpy(&lba, h + 72, 8); memcpy(&cnt, h + 80, 4); memcpy(&esz, h + 84, 4);
            if (cnt <= 1024 && esz >= 128 && esz <= 1024) {
                uint8_t *t = malloc((size_t)cnt * esz);
                if (t && pread(fd, t, (size_t)cnt * esz, (off_t)(lba * ss)) == (ssize_t)((size_t)cnt * esz))
                    for (uint32_t k = 0; k < cnt && !found; k++) found = !memcmp(t + (size_t)k * esz + 16, want, 16);
                free(t);
            }
        }
        close(fd);
    }
    closedir(dir);
    return found;
}

static int find(const char *what)
{
    load();
    for (int i = 0; i < nent; i++) {
        if (!strcasecmp(what, "windows")) {
            if (strcasestr(ents[i].path, "\\Microsoft\\Boot\\bootmgfw.efi") &&
                (!ents[i].hasg || part_exists(ents[i].guid))) return ents[i].num;
        } else if (!strcasecmp(ents[i].label, what)) return ents[i].num;
    }
    return -1;
}

static int to_num(const char *s)
{
    char *end;
    long v = strtol(s, &end, 16);
    if (*s && !*end && v >= 0 && v <= 0xFFFF) return (int)v;
    int n = find(s);
    if (n < 0) { fprintf(stderr, "senja-efiboot: entri '%s' tidak ditemukan\n", s); exit(1); }
    return n;
}

/* --- GPT: ambil data partisi untuk node HD() --------------------------------- */
static void gpt_part(const char *disk, int pn, uint64_t *start, uint64_t *size, uint8_t guid[16])
{
    int fd = open(disk, O_RDONLY);
    if (fd < 0) die("tidak bisa membuka disk");
    int ss = 512;
    ioctl(fd, BLKSSZGET, &ss);
    uint8_t h[512];
    if (pread(fd, h, sizeof h, ss) != (ssize_t)sizeof h || memcmp(h, "EFI PART", 8)) die("disk tidak memakai GPT");
    uint64_t elba; uint32_t esz;
    memcpy(&elba, h + 72, 8); memcpy(&esz, h + 84, 4);
    uint8_t e[128];
    if (esz < 128 || pread(fd, e, 128, (off_t)(elba * ss + (uint64_t)(pn - 1) * esz)) != 128) die("tabel GPT tidak terbaca");
    uint64_t f, l;
    memcpy(&f, e + 32, 8); memcpy(&l, e + 40, 8);
    static const uint8_t zero[16];
    if (!memcmp(e, zero, 16)) die("partisi tidak ada");
    *start = f; *size = l - f + 1;
    memcpy(guid, e + 16, 16);
    close(fd);
}

static int cmd_add(const char *disk, int pn, const char *path, const char *label, int first)
{
    uint64_t st, sz; uint8_t g[16];
    gpt_part(disk, pn, &st, &sz, g);
    uint8_t b[1024];
    size_t i = 0;
    uint32_t a = 1;                                 /* LOAD_OPTION_ACTIVE */
    memcpy(b, &a, 4); i = 6;
    for (const char *c = label; *c; c++) { b[i++] = (uint8_t)*c; b[i++] = 0; }
    b[i++] = 0; b[i++] = 0;
    size_t fp = i;
    b[i] = 4; b[i + 1] = 1; b[i + 2] = 42; b[i + 3] = 0;   /* HD */
    uint32_t p32 = pn; memcpy(b + i + 4, &p32, 4);
    memcpy(b + i + 8, &st, 8); memcpy(b + i + 16, &sz, 8);
    memcpy(b + i + 24, g, 16);
    b[i + 40] = 2; b[i + 41] = 2;                   /* GPT, tanda tangan GUID */
    i += 42;
    size_t pl = strlen(path), fl = 4 + 2 * (pl + 1);
    b[i] = 4; b[i + 1] = 4; b[i + 2] = fl & 0xFF; b[i + 3] = fl >> 8;
    for (size_t k = 0; k <= pl; k++) { b[i + 4 + 2 * k] = (uint8_t)(k < pl ? (path[k] == '/' ? '\\' : path[k]) : 0); b[i + 5 + 2 * k] = 0; }
    i += fl;
    b[i] = 0x7F; b[i + 1] = 0xFF; b[i + 2] = 4; b[i + 3] = 0;
    i += 4;
    uint16_t fpl = (uint16_t)(i - fp);
    memcpy(b + 4, &fpl, 2);

    int num = find(label);                          /* pasang ulang: perbarui entri yang sama */
    if (num < 0) {
        for (num = 0; num <= 0xFFFF; num++) {
            int used = 0;
            for (int k = 0; k < nent; k++) used |= ents[k].num == num;
            if (!used) break;
        }
    }
    char nm[16];
    snprintf(nm, sizeof nm, "Boot%04X", num);
    var_write(nm, b, i);

    size_t n; uint16_t *o = order(&n);
    uint16_t *no = malloc((n + 1) * 2);
    size_t m = 0;
    if (first) no[m++] = num;
    for (size_t k = 0; k < n; k++) if (o[k] != num) no[m++] = o[k];
    if (!first) no[m++] = num;
    var_write("BootOrder", (uint8_t *)no, m * 2);
    printf("%04X\n", num);
    return 0;
}

static void cmd_first(int num)
{
    size_t n; uint16_t *o = order(&n);
    uint16_t *no = malloc((n + 1) * 2);
    size_t m = 0;
    no[m++] = num;
    for (size_t k = 0; k < n; k++) if (o[k] != num) no[m++] = o[k];
    var_write("BootOrder", (uint8_t *)no, m * 2);
}

static void cmd_delete(int num)
{
    size_t n; uint16_t *o = order(&n);
    uint16_t *no = malloc((n + 1) * 2);
    size_t m = 0;
    for (size_t k = 0; k < n; k++) if (o[k] != num) no[m++] = o[k];
    var_write("BootOrder", (uint8_t *)no, m * 2);
    char nm[16];
    snprintf(nm, sizeof nm, "Boot%04X", num);
    var_delete(nm);
}

static void cmd_list(void)
{
    load();
    size_t n, cl = 0; uint16_t *o = order(&n);
    uint16_t *cur = (uint16_t *)var_read("BootCurrent", &cl);
    printf("BootOrder:");
    for (size_t k = 0; k < n; k++) printf(" %04X", o[k]);
    printf("\n");
    for (int i = 0; i < nent; i++)
        printf("%04X%s %c %-28s %s %s\n", ents[i].num, cur && *cur == ents[i].num ? "<" : " ",
               ents[i].active ? '*' : ' ', ents[i].label, ents[i].part, ents[i].path);
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "list")) { cmd_list(); return 0; }
    if (argc >= 6 && !strcmp(argv[1], "add"))
        return cmd_add(argv[2], atoi(argv[3]), argv[4], argv[5], argc > 6 && !strcmp(argv[6], "--first"));
    if (argc == 3 && !strcmp(argv[1], "find")) {
        int n = find(argv[2]);
        if (n < 0) return 1;
        printf("%04X\n", n);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "next")) {
        uint16_t v = (uint16_t)to_num(argv[2]);
        var_write("BootNext", (uint8_t *)&v, 2);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "first")) { cmd_first(to_num(argv[2])); return 0; }
    if (argc == 3 && !strcmp(argv[1], "delete")) { cmd_delete(to_num(argv[2])); return 0; }
    fprintf(stderr, "pakai: senja-efiboot list | add DISK PART PATH LABEL [--first] | find windows|LABEL\n"
                    "                     | next NUM|windows|LABEL | first NUM | delete NUM\n");
    return 2;
}
