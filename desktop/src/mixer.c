/* mixer.c - volume audio lewat antarmuka kontrol ALSA kernel (/dev/snd/controlC*)
 *
 * Tanpa alsa-lib: hanya ioctl SNDRV_CTL_*. Dipakai Senja Desktop (tombol &
 * ikon volume) dan perintah senja-audio.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>
#include "mixer.h"

typedef struct {
    struct snd_ctl_elem_id id;
    int type, count;
    long min, max;
} Elem;

static int card_fd = -1, card_idx = -1;
static char card_name[80];
static Elem *elems;
static int nelems;

static void card_close(void)
{
    if (card_fd >= 0) close(card_fd);
    card_fd = -1;
    free(elems);
    elems = NULL;
    nelems = 0;
}

static int load_elems(int fd, Elem **out)
{
    struct snd_ctl_elem_list l;
    memset(&l, 0, sizeof l);
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) < 0 || !l.count) return 0;
    struct snd_ctl_elem_id *ids = calloc(l.count, sizeof *ids);
    if (!ids) return 0;
    l.space = l.count;
    l.pids = ids;
    if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_LIST, &l) < 0) { free(ids); return 0; }
    Elem *e = calloc(l.used, sizeof *e);
    int n = 0;
    for (unsigned i = 0; e && i < l.used; i++) {
        struct snd_ctl_elem_info inf;
        memset(&inf, 0, sizeof inf);
        inf.id = ids[i];
        if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &inf) < 0) continue;
        if (inf.id.iface != SNDRV_CTL_ELEM_IFACE_MIXER) continue;
        if (inf.type != SNDRV_CTL_ELEM_TYPE_BOOLEAN && inf.type != SNDRV_CTL_ELEM_TYPE_INTEGER) continue;
        e[n].id = inf.id;
        e[n].type = inf.type;
        e[n].count = inf.count > 0 && inf.count <= 128 ? inf.count : 1;
        e[n].min = inf.type == SNDRV_CTL_ELEM_TYPE_INTEGER ? inf.value.integer.min : 0;
        e[n].max = inf.type == SNDRV_CTL_ELEM_TYPE_INTEGER ? inf.value.integer.max : 1;
        n++;
    }
    free(ids);
    *out = e;
    return n;
}

static Elem *find(const char *name)
{
    for (int i = 0; i < nelems; i++)
        if (!strcmp((const char *)elems[i].id.name, name)) return &elems[i];
    return NULL;
}

/* kartu terbaik: analog (HDA/USB) dengan "Master", bukan HDMI */
int mixer_open(void)
{
    if (card_fd >= 0) return card_idx;
    int best = -1, best_score = -100;
    for (int c = 0; c < 8; c++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/snd/controlC%d", c);
        int fd = open(p, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        struct snd_ctl_card_info ci;
        memset(&ci, 0, sizeof ci);
        ioctl(fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci);
        Elem *e = NULL;
        int n = load_elems(fd, &e), score = 0, outs = 0;
        for (int i = 0; i < n; i++) {
            const char *nm = (const char *)e[i].id.name;
            if (!strcmp(nm, "Master Playback Volume")) score += 4;
            if (!strncmp(nm, "Headphone Playback", 18) || !strncmp(nm, "Speaker Playback", 16)) score += 2;
            if (strstr(nm, "Playback Volume")) outs++;
        }
        if (!outs) score -= 5;
        if (strstr((char *)ci.name, "HDMI") || strstr((char *)ci.longname, "HDMI")) score -= 10;
        free(e);
        close(fd);
        if (score > best_score) { best_score = score; best = c; }
    }
    if (best < 0) return -1;
    char p[32];
    snprintf(p, sizeof p, "/dev/snd/controlC%d", best);
    card_fd = open(p, O_RDWR | O_CLOEXEC);
    if (card_fd < 0) return -1;
    struct snd_ctl_card_info ci;
    memset(&ci, 0, sizeof ci);
    ioctl(card_fd, SNDRV_CTL_IOCTL_CARD_INFO, &ci);
    snprintf(card_name, sizeof card_name, "%s", ci.name[0] ? (char *)ci.name : (char *)ci.id);
    nelems = load_elems(card_fd, &elems);
    card_idx = best;
    return best;
}

void mixer_close(void) { card_close(); card_idx = -1; }
const char *mixer_card_name(void) { return card_name; }

static int rd(Elem *e, long *v)
{
    struct snd_ctl_elem_value x;
    memset(&x, 0, sizeof x);
    x.id = e->id;
    if (ioctl(card_fd, SNDRV_CTL_IOCTL_ELEM_READ, &x) < 0) return -1;
    for (int i = 0; i < e->count; i++) v[i] = x.value.integer.value[i];
    return 0;
}

static int wr_all(Elem *e, long val)
{
    struct snd_ctl_elem_value x;
    memset(&x, 0, sizeof x);
    x.id = e->id;
    for (int i = 0; i < e->count; i++) x.value.integer.value[i] = val;
    return ioctl(card_fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &x) < 0 ? -1 : 0;
}

static long pct_to_raw(Elem *e, int pct) { return e->min + ((e->max - e->min) * pct + 50) / 100; }

static int raw_to_pct(Elem *e, long v)
{
    if (e->max <= e->min) return 0;
    return (int)(((v - e->min) * 100 + (e->max - e->min) / 2) / (e->max - e->min));
}

/* elemen volume utama dan saklarnya */
static const char *MAIN[] = { "Master", "PCM", "Speaker", "Headphone", "Front", NULL };

static Elem *main_vol(char *prefix, int n)
{
    char nm[64];
    for (int i = 0; MAIN[i]; i++) {
        snprintf(nm, sizeof nm, "%s Playback Volume", MAIN[i]);
        Elem *e = find(nm);
        if (e) { snprintf(prefix, n, "%s", MAIN[i]); return e; }
    }
    for (int i = 0; i < nelems; i++) {                  /* mis. kartu USB: "<nama> Playback Volume" */
        const char *s = (const char *)elems[i].id.name, *p = strstr(s, " Playback Volume");
        if (p && elems[i].type == SNDRV_CTL_ELEM_TYPE_INTEGER) {
            snprintf(prefix, n, "%.*s", (int)(p - s), s);
            return &elems[i];
        }
    }
    return NULL;
}

static Elem *main_switch(void)
{
    char pre[64], nm[96];
    if (!main_vol(pre, sizeof pre)) return NULL;
    snprintf(nm, sizeof nm, "%s Playback Switch", pre);
    return find(nm);
}

int mixer_get(int *vol, int *muted)
{
    if (mixer_open() < 0) return -1;
    char pre[64];
    Elem *v = main_vol(pre, sizeof pre), *s = main_switch();
    long val[128];
    *vol = 0; *muted = 0;
    if (v && !rd(v, val)) {
        long sum = 0;
        for (int i = 0; i < v->count; i++) sum += val[i];
        *vol = raw_to_pct(v, sum / v->count);
    }
    if (s && !rd(s, val)) *muted = !val[0];
    else if (v && *vol == 0) *muted = 1;
    return v ? 0 : -1;
}

int mixer_set(int vol)
{
    if (mixer_open() < 0) return -1;
    char pre[64];
    Elem *v = main_vol(pre, sizeof pre), *s = main_switch();
    if (!v) return -1;
    vol = vol < 0 ? 0 : vol > 100 ? 100 : vol;
    wr_all(v, pct_to_raw(v, vol));
    if (s) wr_all(s, vol > 0);
    return 0;
}

int mixer_set_mute(int mute)
{
    if (mixer_open() < 0) return -1;
    Elem *s = main_switch();
    if (s) return wr_all(s, !mute);
    return mute ? mixer_set(0) : 0;
}

static int skip_name(const char *nm)
{
    static const char *no[] = { "Mic", "Line", "CD", "Aux", "Beep", "PC Speaker", "Loopback", "Phone",
                                "Front Mic", "Rear Mic", "Internal Mic", "Headset Mic", "Dock Mic", "Video", NULL };
    for (int i = 0; no[i]; i++)
        if (!strncmp(nm, no[i], strlen(no[i]))) return 1;
    return 0;
}

/* nyalakan semua keluaran (HDA bawaannya bisu) dan atur volume awal */
int mixer_init(int vol)
{
    if (mixer_open() < 0) return -1;
    char pre[64];
    Elem *mv = main_vol(pre, sizeof pre);
    for (int i = 0; i < nelems; i++) {
        Elem *e = &elems[i];
        const char *nm = (const char *)e->id.name;
        if (strstr(nm, "Playback Switch") && !skip_name(nm)) wr_all(e, 1);
        else if (strstr(nm, "Playback Volume") && !skip_name(nm))
            wr_all(e, pct_to_raw(e, e == mv ? vol : 100));
        else if (!strcmp(nm, "Capture Switch")) wr_all(e, 1);
        else if (!strcmp(nm, "Capture Volume")) wr_all(e, pct_to_raw(e, 80));
    }
    return card_idx;
}

int mixer_card(void) { return card_idx; }
