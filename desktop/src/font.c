/* font.c - render teks TrueType (stb_truetype) dengan cache glyph */
#include "sde.h"
#include <math.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third_party/stb_truetype.h"

typedef struct {
    stbtt_fontinfo info;
    unsigned char *data;
    int ok;
    int ascent, descent, gap;
} Font;

static Font fonts[FONT_COUNT];
static const char *font_files[FONT_COUNT] = {
    "Inter-Regular.ttf", "Inter-SemiBold.ttf", "JetBrainsMono-Regular.ttf", "JetBrainsMono-Bold.ttf"
};

typedef struct {
    int used;
    int font, size;
    u32 cp;
    int w, h, xoff, yoff;
    float adv;
    u8 *bmp;
} Glyph;

#define GCACHE 8192
static Glyph cache[GCACHE];
static int cache_used;

static unsigned char *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *d = malloc(n);
    if (d && fread(d, 1, n, f) != (size_t)n) { free(d); d = NULL; }
    fclose(f);
    if (len) *len = n;
    return d;
}

int font_init(void)
{
    const char *dir = getenv("SDE_FONTDIR");
    if (!dir) dir = "/usr/share/fonts/senja";
    int any = 0;
    for (int i = 0; i < FONT_COUNT; i++) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", dir, font_files[i]);
        Font *f = &fonts[i];
        f->data = read_file(p, NULL);
        if (f->data && stbtt_InitFont(&f->info, f->data, stbtt_GetFontOffsetForIndex(f->data, 0))) {
            f->ok = 1;
            any = 1;
            stbtt_GetFontVMetrics(&f->info, &f->ascent, &f->descent, &f->gap);
        } else {
            fprintf(stderr, "sde: font %s tidak bisa dimuat\n", p);
        }
    }
    /* cadangan: pakai font apa pun yang ada */
    for (int i = 0; i < FONT_COUNT; i++)
        if (!fonts[i].ok)
            for (int j = 0; j < FONT_COUNT; j++)
                if (fonts[j].ok) { fonts[i] = fonts[j]; break; }
    return any ? 0 : -1;
}

static float scale_of(Font *f, int size) { return stbtt_ScaleForMappingEmToPixels(&f->info, (float)size); }

int font_ascent(int font, int size)
{
    Font *f = &fonts[font];
    return f->ok ? (int)ceilf(f->ascent * scale_of(f, size)) : size;
}

int font_descent(int font, int size)
{
    Font *f = &fonts[font];
    return f->ok ? (int)ceilf(-f->descent * scale_of(f, size)) : size / 4;
}

static Glyph *glyph_get(int font, int size, u32 cp)
{
    unsigned h = (cp * 2654435761u) ^ (unsigned)(font * 977 + size * 131);
    for (int probe = 0; probe < GCACHE; probe++) {
        Glyph *g = &cache[(h + probe) & (GCACHE - 1)];
        if (g->used && g->font == font && g->size == size && g->cp == cp) return g;
        if (!g->used) {
            if (cache_used > GCACHE * 3 / 4) {          /* penuh: kosongkan semua */
                for (int i = 0; i < GCACHE; i++) { free(cache[i].bmp); cache[i].bmp = NULL; cache[i].used = 0; }
                cache_used = 0;
                return glyph_get(font, size, cp);
            }
            Font *f = &fonts[font];
            int gi = f->ok ? stbtt_FindGlyphIndex(&f->info, cp) : 0;
            if (!gi) {                                  /* cari di font lain */
                int alt = (font == FONT_MONO || font == FONT_MONO_BOLD) ? FONT_UI : FONT_MONO;
                if (fonts[alt].ok && stbtt_FindGlyphIndex(&fonts[alt].info, cp)) {
                    f = &fonts[alt];
                    gi = stbtt_FindGlyphIndex(&f->info, cp);
                }
            }
            /* tidak ada di font mana pun: pakai U+FFFD, lalu '?'. Jangan mencari
             * U+FFFD untuk U+FFFD sendiri (rekursi tanpa akhir bila font tidak
             * punya U+FFFD, mis. JetBrains Mono -> stack overflow). */
            if (!gi && cp > 32 && cp != '?') {
                if (cp != 0xFFFD) {
                    Glyph *q = glyph_get(font, size, 0xFFFD);
                    if (q && q->adv > 0) return q;
                }
                return glyph_get(font, size, '?');
            }
            g->used = 1; g->font = font; g->size = size; g->cp = cp; g->bmp = NULL;
            g->w = g->h = 0;
            cache_used++;
            if (!f->ok) { g->adv = size / 2.f; return g; }
            float sc = scale_of(f, size);
            int adv, lsb;
            stbtt_GetGlyphHMetrics(&f->info, gi, &adv, &lsb);
            g->adv = adv * sc;
            g->bmp = stbtt_GetGlyphBitmap(&f->info, sc, sc, gi, &g->w, &g->h, &g->xoff, &g->yoff);
            return g;
        }
    }
    return NULL;
}

int glyph_advance(int font, int size, u32 cp)
{
    Glyph *g = glyph_get(font, size, cp);
    return g ? (int)lroundf(g->adv) : size / 2;
}

static void glyph_blit(Surface *s, Glyph *g, int x, int y, u32 c)
{
    if (!g->bmp) return;
    Rect clip = rect_isect(gfx_get_clip(), (Rect){ 0, 0, s->w, s->h });
    int x0 = x + g->xoff, y0 = y + g->yoff;
    Rect b = rect_isect(clip, (Rect){ x0, y0, g->w, g->h });
    int ca = c >> 24;
    for (int yy = b.y; yy < b.y + b.h; yy++) {
        const u8 *src = &g->bmp[(yy - y0) * g->w + (b.x - x0)];
        u32 *dst = &s->px[yy * s->stride + b.x];
        for (int i = 0; i < b.w; i++) {
            int a = src[i];
            if (!a) continue;
            /* sedikit gamma agar teks tidak tampak tipis */
            a = a + ((255 - a) * a >> 9);
            dst[i] = blend(dst[i], c, a * ca / 255);
        }
    }
}

int utf8_decode(const char *s, int n, u32 *cp)
{
    const u8 *u = (const u8 *)s;
    if (n <= 0) { *cp = 0; return 0; }
    if (u[0] < 0x80) { *cp = u[0]; return 1; }
    int len = (u[0] & 0xE0) == 0xC0 ? 2 : (u[0] & 0xF0) == 0xE0 ? 3 : (u[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (!len || len > n) { *cp = 0xFFFD; return 1; }
    u32 c = u[0] & (0x7F >> len);
    for (int i = 1; i < len; i++) {
        if ((u[i] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        c = (c << 6) | (u[i] & 0x3F);
    }
    *cp = c;
    return len;
}

int utf8_encode(u32 cp, char *o)
{
    if (cp < 0x80) { o[0] = cp; return 1; }
    if (cp < 0x800) { o[0] = 0xC0 | (cp >> 6); o[1] = 0x80 | (cp & 63); return 2; }
    if (cp < 0x10000) { o[0] = 0xE0 | (cp >> 12); o[1] = 0x80 | ((cp >> 6) & 63); o[2] = 0x80 | (cp & 63); return 3; }
    o[0] = 0xF0 | (cp >> 18); o[1] = 0x80 | ((cp >> 12) & 63); o[2] = 0x80 | ((cp >> 6) & 63); o[3] = 0x80 | (cp & 63);
    return 4;
}

int glyph_draw(Surface *s, int font, int size, int x, int baseline, u32 cp, u32 c)
{
    Glyph *g = glyph_get(font, size, cp);
    if (!g) return 0;
    glyph_blit(s, g, x, baseline, c);
    return (int)lroundf(g->adv);
}

int text_draw_n(Surface *s, int font, int size, int x, int baseline, const char *t, int n, u32 c)
{
    float pen = x;
    for (int i = 0; i < n && t[i];) {
        u32 cp;
        int l = utf8_decode(t + i, n - i, &cp);
        if (!l) break;
        i += l;
        Glyph *g = glyph_get(font, size, cp);
        if (!g) continue;
        if (s) glyph_blit(s, g, (int)lroundf(pen), baseline, c);
        pen += g->adv;
    }
    return (int)lroundf(pen) - x;
}

int text_draw(Surface *s, int font, int size, int x, int baseline, const char *t, u32 c)
{
    return text_draw_n(s, font, size, x, baseline, t, (int)strlen(t), c);
}

int text_width_n(int font, int size, const char *t, int n) { return text_draw_n(NULL, font, size, 0, 0, t, n, 0); }
int text_width(int font, int size, const char *t) { return text_width_n(font, size, t, (int)strlen(t)); }

int text_draw_mid(Surface *s, int font, int size, int x, int y, int h, const char *t, u32 c)
{
    int asc = font_ascent(font, size), des = font_descent(font, size);
    int base = y + (h - (asc + des)) / 2 + asc;
    return text_draw(s, font, size, x, base, t, c);
}

int text_draw_center(Surface *s, int font, int size, Rect r, const char *t, u32 c)
{
    int w = text_width(font, size, t);
    return text_draw_mid(s, font, size, r.x + (r.w - w) / 2, r.y, r.h, t, c);
}

/* gambar teks; potong dengan "…" bila terlalu panjang */
void text_draw_fit(Surface *s, int font, int size, int x, int y, int h, int maxw, const char *t, u32 c)
{
    int n = (int)strlen(t);
    if (text_width(font, size, t) <= maxw) { text_draw_mid(s, font, size, x, y, h, t, c); return; }
    int ell = text_width(font, size, "\xE2\x80\xA6");
    while (n > 0 && text_width_n(font, size, t, n) + ell > maxw) {
        n--;
        while (n > 0 && ((u8)t[n] & 0xC0) == 0x80) n--;
    }
    char buf[600];
    n = MIN(n, (int)sizeof buf - 8);
    memcpy(buf, t, n);
    strcpy(buf + n, "\xE2\x80\xA6");
    text_draw_mid(s, font, size, x, y, h, buf, c);
}
