/* senja-audio - atur suara tanpa alsa-lib
 *
 *   senja-audio              status (kartu, volume)
 *   senja-audio 60 | +5 | -5 atur volume (persen)
 *   senja-audio mute | unmute | toggle
 *   senja-audio test         bunyikan nada uji
 *   senja-audio click        bunyi klik singkat (umpan balik tombol volume)
 *   senja-audio init [VOL]   saat boot: nyalakan keluaran, volume awal, /etc/asound.conf
 */
#include "../desktop/src/mixer.c"
#include <math.h>
#include <stdint.h>

/* ---- PCM mentah (ioctl SNDRV_PCM_*) --------------------------------------- */
static struct snd_mask *pmask(struct snd_pcm_hw_params *p, int n) { return &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK]; }
static struct snd_interval *pint(struct snd_pcm_hw_params *p, int n) { return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL]; }

static void set_mask(struct snd_pcm_hw_params *p, int n, unsigned bit)
{
    struct snd_mask *m = pmask(p, n);
    memset(m->bits, 0, sizeof m->bits);
    m->bits[bit >> 5] |= 1u << (bit & 31);
}

static void set_int(struct snd_pcm_hw_params *p, int n, unsigned v)
{
    struct snd_interval *i = pint(p, n);
    i->min = i->max = v;
    i->integer = 1;
}

static int pcm_open(int card, unsigned *rate, unsigned *period)
{
    char path[48];
    snprintf(path, sizeof path, "/dev/snd/pcmC%dD0p", card);
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, 0);                               /* tulis secara blocking */
    static const unsigned rates[] = { 48000, 44100 };
    for (int r = 0; r < 2; r++) {
        struct snd_pcm_hw_params p;
        memset(&p, 0, sizeof p);
        for (int n = SNDRV_PCM_HW_PARAM_FIRST_MASK; n <= SNDRV_PCM_HW_PARAM_LAST_MASK; n++)
            memset(pmask(&p, n)->bits, 0xff, sizeof pmask(&p, n)->bits);
        for (int n = SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; n <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL; n++) {
            pint(&p, n)->min = 0;
            pint(&p, n)->max = ~0u;
        }
        p.rmask = ~0u; p.cmask = 0; p.info = ~0u;
        set_mask(&p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
        set_mask(&p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
        set_mask(&p, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
        set_int(&p, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 16);
        set_int(&p, SNDRV_PCM_HW_PARAM_FRAME_BITS, 32);
        set_int(&p, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
        set_int(&p, SNDRV_PCM_HW_PARAM_RATE, rates[r]);
        set_int(&p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, 1024);
        set_int(&p, SNDRV_PCM_HW_PARAM_PERIODS, 4);
        if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &p) == 0) {
            struct snd_pcm_sw_params sw;
            memset(&sw, 0, sizeof sw);
            sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
            sw.period_step = 1;
            sw.avail_min = 1024;
            sw.start_threshold = 1024;
            sw.stop_threshold = 4096;
            sw.boundary = 4096;
            while (sw.boundary * 2 <= 0x7fffffffUL - 4096) sw.boundary *= 2;
            ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw);
            if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) < 0) break;
            *rate = rates[r];
            *period = 1024;
            return fd;
        }
    }
    close(fd);
    return -1;
}

static int pcm_write(int fd, int16_t *buf, unsigned frames)
{
    while (frames) {
        struct snd_xferi x = { .buf = buf, .frames = frames };
        if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
            if (errno == EPIPE) { ioctl(fd, SNDRV_PCM_IOCTL_PREPARE); continue; }   /* underrun */
            if (errno == EINTR) continue;
            return -1;
        }
        buf += x.result * 2;
        frames -= x.result;
    }
    return 0;
}

/* nada: daftar (frekuensi, durasi ms), amplop halus agar tidak "klik" */
static int play(const float *notes, int nn, float amp)
{
    int card = mixer_open();
    if (card < 0) { fprintf(stderr, "senja-audio: tidak ada kartu suara\n"); return 1; }
    unsigned rate, period;
    int fd = pcm_open(card, &rate, &period);
    if (fd < 0) { fprintf(stderr, "senja-audio: perangkat suara sibuk atau tidak mendukung format\n"); return 1; }
    for (int k = 0; k < nn; k++) {
        float f = notes[2 * k];
        unsigned len = (unsigned)(rate * notes[2 * k + 1] / 1000), fade = rate / 200;
        unsigned rel = len / 2 < fade * 6 ? len / 2 : fade * 6;    /* lepas (fade-out) */
        int16_t *b = malloc(len * 4);
        if (!b) break;
        for (unsigned i = 0; i < len; i++) {
            float env = 1;
            if (i < fade) env = (float)i / fade;
            if (i > len - rel) env = (float)(len - i) / rel;
            float s = f > 0 ? sinf(2 * (float)M_PI * f * i / rate) * amp * env : 0;
            b[2 * i] = b[2 * i + 1] = (int16_t)(s * 32767);
        }
        pcm_write(fd, b, len);
        free(b);
    }
    /* sisa periode: isi hening agar nada terakhir tidak terpotong */
    int16_t z[1024 * 2] = { 0 };
    pcm_write(fd, z, period);
    ioctl(fd, SNDRV_PCM_IOCTL_DRAIN);
    close(fd);
    return 0;
}

static void write_asound_conf(int card)
{
    FILE *f = fopen("/etc/asound.conf", "w");
    if (!f) return;
    fprintf(f, "# dibuat senja-audio saat boot: kartu suara utama\n"
               "defaults.pcm.card %d\ndefaults.ctl.card %d\n", card, card);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *a = argc > 1 ? argv[1] : "";
    if (!strcmp(a, "-h") || !strcmp(a, "--help") || !strcmp(a, "help")) {
        puts("pakai: senja-audio [VOLUME|+N|-N|mute|unmute|toggle|test|init]");
        return 0;
    }
    if (!strcmp(a, "init")) {
        int c = mixer_init(argc > 2 ? atoi(argv[2]) : 70);
        if (c < 0) return 1;
        write_asound_conf(c);
        printf("audio: kartu %d (%s)\n", c, mixer_card_name());
        return 0;
    }
    if (!strcmp(a, "test")) {
        static const float chime[] = { 659.25f, 180, 0, 30, 880.0f, 380 };
        return play(chime, 3, 0.25f);
    }
    if (!strcmp(a, "click")) {
        static const float clk[] = { 1318.5f, 45 };
        return play(clk, 1, 0.12f);
    }
    int vol, muted;
    if (mixer_get(&vol, &muted) < 0) {
        fprintf(stderr, "senja-audio: tidak ada kartu suara (driver audio ada di ISO lengkap; lihat senja-hw)\n");
        return 1;
    }
    if (!*a) {
        printf("%s  volume %d%%%s\n", mixer_card_name(), vol, muted ? "  (bisu)" : "");
        return 0;
    }
    if (!strcmp(a, "mute")) return mixer_set_mute(1) < 0;
    if (!strcmp(a, "unmute")) return mixer_set_mute(0) < 0;
    if (!strcmp(a, "toggle")) return mixer_set_mute(!muted) < 0;
    char *end;
    long n = strtol(a, &end, 10);
    if (*end) { fprintf(stderr, "senja-audio: tidak dikenal: %s\n", a); return 1; }
    if (a[0] == '+' || a[0] == '-') n += vol;
    if (mixer_set((int)n) < 0) return 1;
    mixer_get(&vol, &muted);
    printf("volume %d%%\n", vol);
    return 0;
}
