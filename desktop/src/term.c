/* term.c - emulator terminal (subset xterm-256color) */
#include "sde.h"
#include <pty.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#define SB_MAX 3000
#define DEF_FG 0xFFFFFFFFu
#define DEF_BG 0xFFFFFFFEu
#define TRUEC  0x01000000u
enum { A_BOLD = 1, A_UNDER = 2, A_REV = 4, A_ITALIC = 8, A_DIM = 16 };

typedef struct { u32 ch, fg, bg; u8 attr; } Cell;

typedef struct {
    int fd;
    pid_t pid;
    int cols, rows;
    Cell *scr, *alt_scr;
    int alt;
    Cell **sb;
    int *sbw, sb_start, sb_n;
    int cx, cy, scx, scy;
    Cell pen, spen;
    int top, bot;
    int wrapnext, autowrap, appcursor, cursor_vis, bracket, insert, origin;
    int g0_line, g1_line, shift_out;
    /* parser */
    int st, par[16], np, has_par;
    char priv;
    char osc[256];
    int oscn;
    u8 utf[4];
    int utfn, utfneed;
    u32 last_ch;
    int view;
    /* seleksi (koordinat absolut: baris sb_n + y) */
    int sel_on, sel_ax, sel_ay, sel_bx, sel_by, selecting;
    int fs, cw, chh, asc, pad;
    char title[128];
} Term;

static const u32 PAL16[16] = {
    0x2A2A36, 0xFF6B6B, 0x8BD49C, 0xF7C873, 0x6CB6FF, 0xD38CFF, 0x5FD7D7, 0xD8D8E0,
    0x5C5C70, 0xFF8787, 0xA6E3A1, 0xFFD98A, 0x8CC8FF, 0xE2A8FF, 0x87EEEE, 0xFFFFFF,
};
#define T_FG 0xE6E6EE
#define T_BG 0x1A1A22
#define T_CURSOR 0xF59E5B
#define T_SEL 0x3B4C70

static u32 color_rgb(u32 c, int fg)
{
    if (c == DEF_FG) return T_FG;
    if (c == DEF_BG) return T_BG;
    if (c & TRUEC) return c & 0xFFFFFF;
    if (c < 16) return PAL16[c];
    if (c < 232) {
        static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
        int i = c - 16;
        return (lv[i / 36] << 16) | (lv[(i / 6) % 6] << 8) | lv[i % 6];
    }
    if (c < 256) { int g = 8 + (c - 232) * 10; return (g << 16) | (g << 8) | g; }
    (void)fg;
    return T_FG;
}

static Cell *row(Term *t, int y) { return &(t->alt ? t->alt_scr : t->scr)[y * t->cols]; }

static void clear_cells(Term *t, int y, int x0, int x1)
{
    Cell b = { ' ', DEF_FG, t->pen.bg, 0 };
    Cell *r = row(t, y);
    for (int x = MAX(x0, 0); x < MIN(x1, t->cols); x++) r[x] = b;
}

static void sb_push(Term *t, Cell *line, int w)
{
    Cell *copy = malloc(sizeof(Cell) * w);
    if (!copy) return;
    memcpy(copy, line, sizeof(Cell) * w);
    int idx;
    if (t->sb_n < SB_MAX) idx = (t->sb_start + t->sb_n++) % SB_MAX;
    else { idx = t->sb_start; free(t->sb[idx]); t->sb_start = (t->sb_start + 1) % SB_MAX; }
    t->sb[idx] = copy;
    t->sbw[idx] = w;
    if (t->view) t->view = MIN(t->view + 1, t->sb_n);
}

static Cell *sb_line(Term *t, int i, int *w)
{
    int idx = (t->sb_start + i) % SB_MAX;
    *w = t->sbw[idx];
    return t->sb[idx];
}

static void scroll_up(Term *t, int top, int bot, int n)
{
    n = MIN(n, bot - top + 1);
    for (int i = 0; i < n; i++) {
        if (top == 0 && !t->alt) sb_push(t, row(t, top), t->cols);
        memmove(row(t, top), row(t, top + 1), sizeof(Cell) * t->cols * (bot - top));
        clear_cells(t, bot, 0, t->cols);
    }
    t->sel_on = 0;
}

static void scroll_down(Term *t, int top, int bot, int n)
{
    n = MIN(n, bot - top + 1);
    for (int i = 0; i < n; i++) {
        memmove(row(t, top + 1), row(t, top), sizeof(Cell) * t->cols * (bot - top));
        clear_cells(t, top, 0, t->cols);
    }
}

static void linefeed(Term *t)
{
    if (t->cy == t->bot) scroll_up(t, t->top, t->bot, 1);
    else if (t->cy < t->rows - 1) t->cy++;
}

static void tty_write(Term *t, const char *s, int n)
{
    while (n > 0) {
        ssize_t w = write(t->fd, s, n);
        if (w < 0) { if (errno == EINTR) continue; if (errno == EAGAIN) { usleep(1000); continue; } return; }
        s += w; n -= w;
    }
}
static void tty_puts(Term *t, const char *s) { tty_write(t, s, (int)strlen(s)); }

static u32 dec_graphics(u32 c)
{
    static const u32 map[] = {
        0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518, 0x2510,
        0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C,
        0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
    };
    if (c >= 0x60 && c <= 0x7E) return map[c - 0x60];
    return c;
}

static void put_char(Term *t, u32 c)
{
    if ((t->shift_out ? t->g1_line : t->g0_line)) c = dec_graphics(c);
    if (t->wrapnext && t->autowrap) {
        t->cx = 0;
        linefeed(t);
        t->wrapnext = 0;
    }
    Cell *r = row(t, t->cy);
    if (t->insert && t->cx < t->cols - 1)
        memmove(&r[t->cx + 1], &r[t->cx], sizeof(Cell) * (t->cols - t->cx - 1));
    r[t->cx] = (Cell){ c, t->pen.fg, t->pen.bg, t->pen.attr };
    t->last_ch = c;
    if (t->cx < t->cols - 1) t->cx++;
    else t->wrapnext = 1;
}

static void reset(Term *t)
{
    t->pen = (Cell){ ' ', DEF_FG, DEF_BG, 0 };
    t->top = 0; t->bot = t->rows - 1;
    t->autowrap = 1; t->cursor_vis = 1;
    t->appcursor = t->bracket = t->insert = t->origin = 0;
    t->g0_line = t->g1_line = t->shift_out = 0;
    t->cx = t->cy = 0;
    t->wrapnext = 0;
    for (int y = 0; y < t->rows; y++) clear_cells(t, y, 0, t->cols);
}

static int P(Term *t, int i, int def) { return (i < t->np && t->par[i] > 0) ? t->par[i] : def; }

static void set_alt(Term *t, int on, int save)
{
    if (on == t->alt) return;
    if (on && save) { t->scx = t->cx; t->scy = t->cy; t->spen = t->pen; }
    t->alt = on;
    if (on) for (int y = 0; y < t->rows; y++) clear_cells(t, y, 0, t->cols);
    if (!on && save) { t->cx = CLAMP(t->scx, 0, t->cols - 1); t->cy = CLAMP(t->scy, 0, t->rows - 1); t->pen = t->spen; }
    t->view = 0;
    t->sel_on = 0;
}

static void sgr(Term *t)
{
    if (!t->np) { t->np = 1; t->par[0] = 0; }
    for (int i = 0; i < t->np; i++) {
        int p = t->par[i];
        if (p == 0) t->pen = (Cell){ ' ', DEF_FG, DEF_BG, 0 };
        else if (p == 1) t->pen.attr |= A_BOLD;
        else if (p == 2) t->pen.attr |= A_DIM;
        else if (p == 3) t->pen.attr |= A_ITALIC;
        else if (p == 4) t->pen.attr |= A_UNDER;
        else if (p == 7) t->pen.attr |= A_REV;
        else if (p == 22) t->pen.attr &= ~(A_BOLD | A_DIM);
        else if (p == 23) t->pen.attr &= ~A_ITALIC;
        else if (p == 24) t->pen.attr &= ~A_UNDER;
        else if (p == 27) t->pen.attr &= ~A_REV;
        else if (p >= 30 && p <= 37) t->pen.fg = p - 30;
        else if (p == 39) t->pen.fg = DEF_FG;
        else if (p >= 40 && p <= 47) t->pen.bg = p - 40;
        else if (p == 49) t->pen.bg = DEF_BG;
        else if (p >= 90 && p <= 97) t->pen.fg = p - 90 + 8;
        else if (p >= 100 && p <= 107) t->pen.bg = p - 100 + 8;
        else if (p == 38 || p == 48) {
            u32 col = DEF_FG;
            if (i + 2 < t->np && t->par[i + 1] == 5) { col = t->par[i + 2] & 255; i += 2; }
            else if (i + 4 < t->np && t->par[i + 1] == 2) {
                col = TRUEC | ((t->par[i + 2] & 255) << 16) | ((t->par[i + 3] & 255) << 8) | (t->par[i + 4] & 255);
                i += 4;
            } else break;
            if (p == 38) t->pen.fg = col; else t->pen.bg = col;
        }
    }
}

static void csi(Term *t, char f)
{
    int n = P(t, 0, 1);
    Cell *r;
    switch (f) {
    case '@': r = row(t, t->cy); n = MIN(n, t->cols - t->cx);
        memmove(&r[t->cx + n], &r[t->cx], sizeof(Cell) * (t->cols - t->cx - n));
        clear_cells(t, t->cy, t->cx, t->cx + n); break;
    case 'A': t->cy = MAX(t->cy - n, t->cy >= t->top ? t->top : 0); break;
    case 'B': case 'e': t->cy = MIN(t->cy + n, t->cy <= t->bot ? t->bot : t->rows - 1); break;
    case 'C': case 'a': t->cx = MIN(t->cx + n, t->cols - 1); break;
    case 'D': t->cx = MAX(t->cx - n, 0); break;
    case 'E': t->cx = 0; t->cy = MIN(t->cy + n, t->rows - 1); break;
    case 'F': t->cx = 0; t->cy = MAX(t->cy - n, 0); break;
    case 'G': case '`': t->cx = CLAMP(n - 1, 0, t->cols - 1); break;
    case 'H': case 'f':
        t->cy = CLAMP(P(t, 0, 1) - 1 + (t->origin ? t->top : 0), 0, t->rows - 1);
        t->cx = CLAMP(P(t, 1, 1) - 1, 0, t->cols - 1);
        break;
    case 'd': t->cy = CLAMP(n - 1, 0, t->rows - 1); break;
    case 'J': {
        int m = t->np ? t->par[0] : 0;
        if (m == 0) { clear_cells(t, t->cy, t->cx, t->cols); for (int y = t->cy + 1; y < t->rows; y++) clear_cells(t, y, 0, t->cols); }
        else if (m == 1) { clear_cells(t, t->cy, 0, t->cx + 1); for (int y = 0; y < t->cy; y++) clear_cells(t, y, 0, t->cols); }
        else if (m == 2 || m == 3) {
            for (int y = 0; y < t->rows; y++) clear_cells(t, y, 0, t->cols);
            if (m == 3) { for (int i = 0; i < t->sb_n; i++) { int w; free(sb_line(t, i, &w)); } t->sb_n = 0; t->sb_start = 0; t->view = 0; }
        }
        break;
    }
    case 'K': {
        int m = t->np ? t->par[0] : 0;
        if (m == 0) clear_cells(t, t->cy, t->cx, t->cols);
        else if (m == 1) clear_cells(t, t->cy, 0, t->cx + 1);
        else clear_cells(t, t->cy, 0, t->cols);
        break;
    }
    case 'L': if (t->cy >= t->top && t->cy <= t->bot) scroll_down(t, t->cy, t->bot, n); break;
    case 'M': if (t->cy >= t->top && t->cy <= t->bot) scroll_up(t, t->cy, t->bot, n); break;
    case 'P': r = row(t, t->cy); n = MIN(n, t->cols - t->cx);
        memmove(&r[t->cx], &r[t->cx + n], sizeof(Cell) * (t->cols - t->cx - n));
        clear_cells(t, t->cy, t->cols - n, t->cols); break;
    case 'S': scroll_up(t, t->top, t->bot, n); break;
    case 'T': scroll_down(t, t->top, t->bot, n); break;
    case 'X': clear_cells(t, t->cy, t->cx, t->cx + n); break;
    case 'b': for (int i = 0; i < n && i < 1000; i++) put_char(t, t->last_ch); break;
    case 'm': sgr(t); break;
    case 'r':
        t->top = CLAMP(P(t, 0, 1) - 1, 0, t->rows - 1);
        t->bot = CLAMP(P(t, 1, t->rows) - 1, 0, t->rows - 1);
        if (t->top >= t->bot) { t->top = 0; t->bot = t->rows - 1; }
        t->cx = 0; t->cy = t->origin ? t->top : 0;
        break;
    case 's': t->scx = t->cx; t->scy = t->cy; break;
    case 'u': t->cx = CLAMP(t->scx, 0, t->cols - 1); t->cy = CLAMP(t->scy, 0, t->rows - 1); break;
    case 'n':
        if (P(t, 0, 0) == 6) { char b[32]; snprintf(b, sizeof b, "\033[%d;%dR", t->cy + 1, t->cx + 1); tty_puts(t, b); }
        else if (P(t, 0, 0) == 5) tty_puts(t, "\033[0n");
        break;
    case 'c':
        if (t->priv == '>') tty_puts(t, "\033[>0;10;0c");
        else tty_puts(t, "\033[?62;22c");
        break;
    case 'h': case 'l': {
        int on = f == 'h';
        for (int i = 0; i < t->np; i++) {
            int m = t->par[i];
            if (t->priv == '?') {
                if (m == 1) t->appcursor = on;
                else if (m == 6) { t->origin = on; t->cx = 0; t->cy = on ? t->top : 0; }
                else if (m == 7) t->autowrap = on;
                else if (m == 25) t->cursor_vis = on;
                else if (m == 47 || m == 1047) set_alt(t, on, 0);
                else if (m == 1049) set_alt(t, on, 1);
                else if (m == 1048) { if (on) { t->scx = t->cx; t->scy = t->cy; } else { t->cx = CLAMP(t->scx, 0, t->cols - 1); t->cy = CLAMP(t->scy, 0, t->rows - 1); } }
                else if (m == 2004) t->bracket = on;
            } else if (m == 4) t->insert = on;
        }
        break;
    }
    }
    t->wrapnext = 0;
}

static void esc(Term *t, char c)
{
    switch (c) {
    case 'c': reset(t); break;
    case '7': t->scx = t->cx; t->scy = t->cy; t->spen = t->pen; break;
    case '8': t->cx = CLAMP(t->scx, 0, t->cols - 1); t->cy = CLAMP(t->scy, 0, t->rows - 1); t->pen = t->spen; break;
    case 'D': linefeed(t); break;
    case 'E': t->cx = 0; linefeed(t); break;
    case 'M': if (t->cy == t->top) scroll_down(t, t->top, t->bot, 1); else if (t->cy > 0) t->cy--; break;
    }
    t->wrapnext = 0;
}

static void feed(Term *t, const u8 *buf, int len)
{
    for (int i = 0; i < len; i++) {
        u8 c = buf[i];
        /* status parser: 0 normal, 1 ESC, 2 CSI, 3 OSC, 4 OSC-ESC, 5 charset G0, 6 charset G1, 7 DCS */
        if (t->st == 3 || t->st == 4) {
            if (c == 7 || (t->st == 4 && c == '\\')) {
                t->osc[t->oscn] = 0;
                if ((t->osc[0] == '0' || t->osc[0] == '2') && t->osc[1] == ';')
                    snprintf(t->title, sizeof t->title, "%s", t->osc + 2);
                t->st = 0;
            } else if (c == 27) t->st = 4;
            else { if (t->oscn < (int)sizeof t->osc - 1) t->osc[t->oscn++] = c; t->st = 3; }
            continue;
        }
        if (t->st == 7) { if (c == 27) t->st = 8; else if (c == 7) t->st = 0; continue; }
        if (t->st == 8) { t->st = c == '\\' ? 0 : 7; continue; }
        if (c < 32 || c == 127) {
            switch (c) {
            case 7: break;
            case 8: if (t->cx > 0) t->cx--; t->wrapnext = 0; break;
            case 9: t->cx = MIN((t->cx / 8 + 1) * 8, t->cols - 1); break;
            case 10: case 11: case 12: linefeed(t); break;
            case 13: t->cx = 0; t->wrapnext = 0; break;
            case 14: t->shift_out = 1; break;
            case 15: t->shift_out = 0; break;
            case 24: case 26: t->st = 0; break;
            case 27: t->st = 1; t->np = 0; t->priv = 0; t->has_par = 0; memset(t->par, 0, sizeof t->par); break;
            }
            continue;
        }
        if (t->st == 1) {
            if (c == '[') t->st = 2;
            else if (c == ']') { t->st = 3; t->oscn = 0; }
            else if (c == '(') t->st = 5;
            else if (c == ')') t->st = 6;
            else if (c == 'P') t->st = 7;
            else if (c == '#' || c == '%' || c == ' ') t->st = 9;
            else { esc(t, c); t->st = 0; }
            continue;
        }
        if (t->st == 9) { t->st = 0; continue; }
        if (t->st == 5 || t->st == 6) {
            int line = c == '0';
            if (t->st == 5) t->g0_line = line; else t->g1_line = line;
            t->st = 0;
            continue;
        }
        if (t->st == 2) {
            if (c >= '0' && c <= '9') {
                if (!t->has_par) { t->has_par = 1; if (t->np == 0) t->np = 1; }
                if (t->np - 1 < 16) t->par[t->np - 1] = MIN(t->par[t->np - 1] * 10 + (c - '0'), 99999);
            } else if (c == ';' || c == ':') {
                if (!t->has_par) { t->np = MAX(t->np, 1); }
                if (t->np < 16) t->np++;
                t->has_par = 1;
            } else if (c == '?' || c == '>' || c == '=' || c == '!') t->priv = c;
            else if (c >= 0x40 && c <= 0x7E) { csi(t, c); t->st = 0; }
            continue;
        }
        /* UTF-8 */
        if (t->utfneed) {
            if ((c & 0xC0) == 0x80) {
                t->utf[t->utfn++] = c;
                if (t->utfn == t->utfneed) {
                    u32 cp;
                    utf8_decode((char *)t->utf, t->utfn, &cp);
                    t->utfneed = 0;
                    put_char(t, cp);
                }
                continue;
            }
            t->utfneed = 0;
            put_char(t, 0xFFFD);
        }
        if (c >= 0xC0) {
            t->utfneed = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
            t->utf[0] = c;
            t->utfn = 1;
            continue;
        }
        if (c >= 0x80) { put_char(t, 0xFFFD); continue; }
        put_char(t, c);
    }
}

/* --------------------------------------------------------------- ukuran */
static void metrics(Term *t)
{
    t->cw = glyph_advance(FONT_MONO, t->fs, 'M');
    t->chh = (t->fs * 138 + 50) / 100;
    int a = font_ascent(FONT_MONO, t->fs), d = font_descent(FONT_MONO, t->fs);
    t->asc = (t->chh - (a + d)) / 2 + a;
    t->pad = SC(8);
}

static void term_resize(Window *w)
{
    Term *t = w->data;
    int cols = MAX((w->surf.w - 2 * t->pad) / t->cw, 10);
    int rows = MAX((w->surf.h - 2 * t->pad) / t->chh, 3);
    if (cols == t->cols && rows == t->rows && t->scr) return;
    Cell *ns = malloc(sizeof(Cell) * cols * rows), *na = malloc(sizeof(Cell) * cols * rows);
    if (!ns || !na) { free(ns); free(na); return; }
    Cell b = { ' ', DEF_FG, DEF_BG, 0 };
    for (int i = 0; i < cols * rows; i++) ns[i] = na[i] = b;
    int off = 0;
    if (t->scr) {
        off = MAX(0, t->cy - (rows - 1));
        if (!t->alt) for (int y = 0; y < off; y++) sb_push(t, &t->scr[y * t->cols], t->cols);
        for (int y = 0; y < rows && y + off < t->rows; y++) {
            memcpy(&ns[y * cols], &t->scr[(y + off) * t->cols], sizeof(Cell) * MIN(cols, t->cols));
            memcpy(&na[y * cols], &t->alt_scr[(y + off) * t->cols], sizeof(Cell) * MIN(cols, t->cols));
        }
        free(t->scr);
        free(t->alt_scr);
    }
    t->scr = ns; t->alt_scr = na;
    t->cols = cols; t->rows = rows;
    t->cy = CLAMP(t->cy - off, 0, rows - 1);
    t->cx = CLAMP(t->cx, 0, cols - 1);
    t->top = 0; t->bot = rows - 1;
    t->sel_on = 0;
    if (t->fd >= 0) {
        struct winsize ws = { rows, cols, (unsigned short)w->surf.w, (unsigned short)w->surf.h };
        ioctl(t->fd, TIOCSWINSZ, &ws);
    }
}

static void update_title(Window *w)
{
    Term *t = w->data;
    char buf[200];
    if (t->title[0]) snprintf(buf, sizeof buf, "%s \xE2\x80\x94 %d\xC3\x97%d", t->title, t->cols, t->rows);
    else snprintf(buf, sizeof buf, "root \xE2\x80\x94 sh \xE2\x80\x94 %d\xC3\x97%d", t->cols, t->rows);
    wm_set_title(w, buf);
}

/* --------------------------------------------------------------- gambar */
static int in_sel(Term *t, int x, int ay)
{
    if (!t->sel_on) return 0;
    int ax0 = t->sel_ax, ay0 = t->sel_ay, ax1 = t->sel_bx, ay1 = t->sel_by;
    if (ay1 < ay0 || (ay1 == ay0 && ax1 < ax0)) { int tx = ax0, ty = ay0; ax0 = ax1; ay0 = ay1; ax1 = tx; ay1 = ty; }
    if (ay < ay0 || ay > ay1) return 0;
    if (ay == ay0 && x < ax0) return 0;
    if (ay == ay1 && x > ax1) return 0;
    return 1;
}

static void term_draw(Window *w)
{
    Term *t = w->data;
    Surface *s = &w->surf;
    fill_rect(s, 0, 0, s->w, s->h, HEX(T_BG));
    int focused = wm_focused() == w;
    for (int y = 0; y < t->rows; y++) {
        Cell *line;
        int lw;
        int abs_y = t->sb_n - t->view + y;
        if (y < t->view) line = sb_line(t, t->sb_n - t->view + y, &lw);
        else { line = row(t, y - t->view); lw = t->cols; }
        int py = t->pad + y * t->chh;
        for (int x = 0; x < t->cols && x < lw; x++) {
            Cell c = line[x];
            u32 fg = color_rgb(c.fg, 1), bg = color_rgb(c.bg, 0);
            if ((c.attr & A_BOLD) && c.fg < 8) fg = PAL16[c.fg + 8];
            if (c.attr & A_REV) { u32 tmp = fg; fg = bg; bg = tmp; }
            if (in_sel(t, x, abs_y)) bg = T_SEL;
            if (c.attr & A_DIM) fg = mix(HEX(fg), HEX(bg), .4f) & 0xFFFFFF;
            int px = t->pad + x * t->cw;
            int is_cur = focused || 1;
            (void)is_cur;
            if (bg != T_BG) fill_rect(s, px, py, t->cw, t->chh, HEX(bg));
            int cur = t->view == 0 && t->cursor_vis && y == t->cy && x == t->cx;
            if (cur && focused) { fill_rect(s, px, py, t->cw, t->chh, HEX(T_CURSOR)); fg = T_BG; }
            if (c.ch > 32 && c.ch != 0xA0) {
                if (c.ch >= 0x2500 && c.ch <= 0x257F && (c.ch == 0x2500 || c.ch == 0x2502)) {
                    /* garis kotak digambar agar menyambung sempurna */
                    if (c.ch == 0x2500) fill_rect(s, px, py + t->chh / 2, t->cw, MAX(S, 1), HEX(fg));
                    else fill_rect(s, px + t->cw / 2, py, MAX(S, 1), t->chh, HEX(fg));
                } else if (c.ch == 0x2588) fill_rect(s, px, py, t->cw, t->chh, HEX(fg));
                else glyph_draw(s, (c.attr & A_BOLD) ? FONT_MONO_BOLD : FONT_MONO, t->fs, px, py + t->asc, c.ch, HEX(fg));
            }
            if (c.attr & A_UNDER) fill_rect(s, px, py + t->asc + SC(2), t->cw, MAX(S, 1), HEX(fg));
            if (cur && !focused) stroke_rrect(s, px, py, t->cw, t->chh, 0, HEX(T_CURSOR));
        }
    }
    if (t->view) {
        char b[64];
        snprintf(b, sizeof b, "\xE2\x86\x91 %d baris", t->view);
        int tw = text_width(FONT_UI, SC(12), b) + SC(16);
        fill_rrect(s, s->w - tw - SC(10), SC(8), tw, SC(22), SC(11), ARGB(200, 60, 60, 80));
        text_draw_center(s, FONT_UI, SC(12), (Rect){ s->w - tw - SC(10), SC(8), tw, SC(22) }, b, HEX(0xFFFFFF));
    }
}

/* --------------------------------------------------------------- input */
static void copy_sel(Term *t)
{
    if (!t->sel_on) return;
    int ax0 = t->sel_ax, ay0 = t->sel_ay, ax1 = t->sel_bx, ay1 = t->sel_by;
    if (ay1 < ay0 || (ay1 == ay0 && ax1 < ax0)) { int tx = ax0, ty = ay0; ax0 = ax1; ay0 = ay1; ax1 = tx; ay1 = ty; }
    size_t cap = 4096, n = 0;
    char *out = malloc(cap);
    if (!out) return;
    for (int ay = ay0; ay <= ay1; ay++) {
        Cell *line;
        int lw;
        if (ay < t->sb_n) line = sb_line(t, ay, &lw);
        else if (ay - t->sb_n < t->rows) { line = row(t, ay - t->sb_n); lw = t->cols; }
        else break;
        int x0 = ay == ay0 ? ax0 : 0, x1 = ay == ay1 ? ax1 : lw - 1;
        int end = MIN(x1, lw - 1);
        while (end >= x0 && line[end].ch == ' ') end--;      /* buang spasi di ujung */
        for (int x = x0; x <= end; x++) {
            if (n + 8 >= cap) { cap *= 2; char *nn = realloc(out, cap); if (!nn) { free(out); return; } out = nn; }
            n += utf8_encode(line[x].ch ? line[x].ch : ' ', out + n);
        }
        if (ay != ay1) { if (n + 2 >= cap) { cap *= 2; char *nn = realloc(out, cap); if (!nn) { free(out); return; } out = nn; } out[n++] = '\n'; }
    }
    clipboard_set(out, (int)n);
    free(out);
}

static void paste(Term *t)
{
    if (!g_clipboard) return;
    if (t->bracket) tty_puts(t, "\033[200~");
    for (const char *p = g_clipboard; *p; p++) {
        char c = *p == '\n' ? '\r' : *p;
        tty_write(t, &c, 1);
    }
    if (t->bracket) tty_puts(t, "\033[201~");
    t->view = 0;
}

static void set_font(Window *w, int fs)
{
    Term *t = w->data;
    t->fs = CLAMP(fs, SC(9), SC(28));
    metrics(t);
    term_resize(w);
    update_title(w);
    wm_window_dirty(w);
}

static void term_action(Window *w, int act)
{
    Term *t = w->data;
    switch (act) {
    case 1001: terminal_open(getenv("HOME"), NULL); break;
    case 1002: copy_sel(t); break;
    case 1003: paste(t); break;
    case 1004:
        t->sel_on = 1; t->sel_ax = 0; t->sel_ay = 0; t->sel_bx = t->cols - 1; t->sel_by = t->sb_n + t->rows - 1;
        break;
    case 1005:
        for (int i = 0; i < t->sb_n; i++) { int lw; free(sb_line(t, i, &lw)); }
        t->sb_n = 0; t->sb_start = 0; t->view = 0;
        tty_puts(t, "\014");
        break;
    case 1006: set_font(w, t->fs + S); break;
    case 1007: set_font(w, t->fs - S); break;
    case 1008: set_font(w, SC(13)); break;
    }
    wm_window_dirty(w);
}

static void term_key(Window *w, Event *e)
{
    Term *t = w->data;
    int m = e->mods, k = e->key;
    int cs = (m & MOD_CTRL) && (m & MOD_SHIFT);
    if ((cs || (m & MOD_SUPER)) && k == KEY_C) { term_action(w, 1002); return; }
    if ((cs || (m & MOD_SUPER)) && k == KEY_V) { term_action(w, 1003); return; }
    if ((m & MOD_SUPER) && k == KEY_K) { term_action(w, 1005); return; }
    if ((m & MOD_SUPER) && k == KEY_A) { term_action(w, 1004); return; }
    if ((cs || (m & MOD_SUPER)) && (k == KEY_EQUAL || k == KEY_KPPLUS)) { term_action(w, 1006); return; }
    if ((cs || (m & MOD_SUPER)) && (k == KEY_MINUS || k == KEY_KPMINUS)) { term_action(w, 1007); return; }
    if ((cs || (m & MOD_SUPER)) && k == KEY_0) { term_action(w, 1008); return; }
    if ((cs || (m & MOD_SUPER)) && k == KEY_N) { term_action(w, 1001); return; }
    if ((m & MOD_SHIFT) && (k == KEY_PAGEUP || k == KEY_PAGEDOWN)) {
        int d = t->rows - 1;
        t->view = CLAMP(t->view + (k == KEY_PAGEUP ? d : -d), 0, t->sb_n);
        wm_window_dirty(w);
        return;
    }
    if (m & MOD_SUPER) return;
    const char *seq = NULL;
    char buf[16];
    int mod = 1 + ((m & MOD_SHIFT) ? 1 : 0) + ((m & MOD_ALT) ? 2 : 0) + ((m & MOD_CTRL) ? 4 : 0);
    const char *arrows = "ABCD";
    int ai = k == KEY_UP ? 0 : k == KEY_DOWN ? 1 : k == KEY_RIGHT ? 2 : k == KEY_LEFT ? 3 : -1;
    if (ai >= 0) {
        if (mod > 1) snprintf(buf, sizeof buf, "\033[1;%d%c", mod, arrows[ai]);
        else snprintf(buf, sizeof buf, t->appcursor ? "\033O%c" : "\033[%c", arrows[ai]);
        seq = buf;
    } else switch (k) {
    case KEY_ENTER: case KEY_KPENTER: seq = "\r"; break;
    case KEY_BACKSPACE: seq = (m & MOD_CTRL) ? "\027" : (m & MOD_ALT) ? "\033\177" : "\177"; break;
    case KEY_TAB: seq = (m & MOD_SHIFT) ? "\033[Z" : "\t"; break;
    case KEY_ESC: seq = "\033"; break;
    case KEY_HOME: seq = t->appcursor ? "\033OH" : "\033[H"; break;
    case KEY_END: seq = t->appcursor ? "\033OF" : "\033[F"; break;
    case KEY_PAGEUP: seq = "\033[5~"; break;
    case KEY_PAGEDOWN: seq = "\033[6~"; break;
    case KEY_INSERT: seq = "\033[2~"; break;
    case KEY_DELETE: seq = "\033[3~"; break;
    case KEY_F1: seq = "\033OP"; break;
    case KEY_F2: seq = "\033OQ"; break;
    case KEY_F3: seq = "\033OR"; break;
    case KEY_F4: seq = "\033OS"; break;
    case KEY_F5: seq = "\033[15~"; break;
    case KEY_F6: seq = "\033[17~"; break;
    case KEY_F7: seq = "\033[18~"; break;
    case KEY_F8: seq = "\033[19~"; break;
    case KEY_F9: seq = "\033[20~"; break;
    case KEY_F10: seq = "\033[21~"; break;
    case KEY_F11: seq = "\033[23~"; break;
    case KEY_F12: seq = "\033[24~"; break;
    }
    if (!seq && e->ch) {
        int c = e->ch;
        int n = 0;
        if (m & MOD_ALT) buf[n++] = 27;
        if (m & MOD_CTRL) {
            if (c >= 'a' && c <= 'z') c -= 96;
            else if (c >= 'A' && c <= 'Z') c -= 64;
            else if (c == ' ' || c == '@' || c == '2') c = 0;
            else if (c == '[' || c == '3') c = 27;
            else if (c == '\\' || c == '4') c = 28;
            else if (c == ']' || c == '5') c = 29;
            else if (c == '^' || c == '6') c = 30;
            else if (c == '_' || c == '-' || c == '7') c = 31;
            else if (c == '/') c = 31;
        }
        buf[n++] = (char)c;
        tty_write(t, buf, n);
    } else if (seq) tty_puts(t, seq);
    else return;
    if (t->view || t->sel_on) { t->view = 0; t->sel_on = 0; wm_window_dirty(w); }
}

static void cell_at(Term *t, int x, int y, int *cx, int *ay)
{
    *cx = CLAMP((x - t->pad) / t->cw, 0, t->cols - 1);
    int ry = CLAMP((y - t->pad) / t->chh, 0, t->rows - 1);
    *ay = t->sb_n - t->view + ry;
}

static int cell_ch(Term *t, int x, int ay)
{
    Cell *line;
    int lw;
    if (ay < t->sb_n) line = sb_line(t, ay, &lw);
    else { line = row(t, ay - t->sb_n); lw = t->cols; }
    return x < lw ? (int)line[x].ch : ' ';
}

static int wordch(int c) { return c > 32 && !strchr("\"'`()[]{}<>|;,", c); }

static void term_mouse(Window *w, Event *e, int x, int y)
{
    Term *t = w->data;
    if (e->type == E_SCROLL) {
        if (t->alt) {
            for (int i = 0; i < 3; i++) tty_puts(t, e->dy > 0 ? (t->appcursor ? "\033OA" : "\033[A") : (t->appcursor ? "\033OB" : "\033[B"));
        } else {
            t->view = CLAMP(t->view + e->dy * 3, 0, t->sb_n);
            wm_window_dirty(w);
        }
        return;
    }
    if (e->type == E_DOWN && e->button == 1) {
        int cx, ay;
        cell_at(t, x, y, &cx, &ay);
        t->sel_ax = t->sel_bx = cx;
        t->sel_ay = t->sel_by = ay;
        t->sel_on = 0;
        t->selecting = 1;
        if (e->clicks == 2) {
            int a = cx, b = cx;
            while (a > 0 && wordch(cell_ch(t, a - 1, ay))) a--;
            while (b < t->cols - 1 && wordch(cell_ch(t, b + 1, ay))) b++;
            t->sel_ax = a; t->sel_bx = b; t->sel_on = 1;
        } else if (e->clicks >= 3) {
            t->sel_ax = 0; t->sel_bx = t->cols - 1; t->sel_on = 1;
        }
        wm_window_dirty(w);
    } else if (e->type == E_DOWN && e->button == 3) {
        paste(t);
    } else if (e->type == E_DOWN && e->button == 2) {
        paste(t);
    } else if (e->type == E_MOTION && t->selecting) {
        int cx, ay;
        cell_at(t, x, y, &cx, &ay);
        if (cx != t->sel_bx || ay != t->sel_by) {
            t->sel_bx = cx; t->sel_by = ay; t->sel_on = 1;
            wm_window_dirty(w);
        }
    } else if (e->type == E_UP && e->button == 1) {
        t->selecting = 0;
    }
}

static int term_cursor(Window *w, int x, int y) { (void)w; (void)x; (void)y; return CUR_TEXT; }

static int term_pollfd(Window *w) { return ((Term *)w->data)->fd; }

static void term_readable(Window *w)
{
    Term *t = w->data;
    u8 buf[16384];
    int total = 0;
    while (total < 256 * 1024) {
        ssize_t n = read(t->fd, buf, sizeof buf);
        if (n > 0) { feed(t, buf, (int)n); total += n; continue; }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
        /* EOF / EIO: shell selesai */
        wm_close(w, 1);
        return;
    }
    if (total) {
        if (t->view == 0) t->view = 0;
        update_title(w);
        wm_window_dirty(w);
    }
}

static void term_destroy(Window *w)
{
    Term *t = w->data;
    if (t->pid > 0) { kill(-t->pid, SIGHUP); kill(t->pid, SIGHUP); waitpid(t->pid, NULL, WNOHANG); }
    if (t->fd >= 0) close(t->fd);
    for (int i = 0; i < t->sb_n; i++) { int lw; free(sb_line(t, i, &lw)); }
    free(t->sb); free(t->sbw);
    free(t->scr); free(t->alt_scr);
    free(t);
}

static int term_menus(Window *w, Menu *m, int max)
{
    (void)w;
    if (max < 3) return 0;
    m[0] = (Menu){ "Shell", { { "Jendela Baru", "Super+N", 1001, 0 }, { "Tutup Jendela", "Super+W", 0, MI_DISABLED } }, 1 };
    m[1] = (Menu){ "Edit", { { "Salin", "Ctrl+Shift+C", 1002, 0 }, { "Tempel", "Ctrl+Shift+V", 1003, 0 },
                             { "Pilih Semua", "Super+A", 1004, 0 }, { NULL, NULL, 0, MI_SEP }, { "Bersihkan Layar", "Super+K", 1005, 0 } }, 5 };
    m[2] = (Menu){ "Tampilan", { { "Perbesar Teks", "Ctrl+Shift+=", 1006, 0 }, { "Perkecil Teks", "Ctrl+Shift+-", 1007, 0 },
                                 { "Ukuran Normal", "Ctrl+Shift+0", 1008, 0 } }, 3 };
    return 3;
}

const AppClass APP_TERMINAL = {
    .name = "Terminal", .icon = IC_TERMINAL,
    .draw = term_draw, .key = term_key, .mouse = term_mouse, .resize = term_resize,
    .destroy = term_destroy, .pollfd = term_pollfd, .readable = term_readable,
    .menus = term_menus, .action = term_action, .cursor = term_cursor,
};

Window *terminal_open(const char *cwd, const char *cmd)
{
    Term *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->sb = calloc(SB_MAX, sizeof *t->sb);
    t->sbw = calloc(SB_MAX, sizeof *t->sbw);
    t->fd = -1;
    t->fs = SC(13);
    metrics(t);
    int cw = 84 * t->cw + 2 * t->pad, ch = 26 * t->chh + 2 * t->pad;
    Window *w = wm_open(&APP_TERMINAL, cw, ch);
    if (!w) { free(t->sb); free(t->sbw); free(t); return NULL; }
    w->data = t;
    w->tb_color = HEX(0x2B2A33);
    w->tb_dark = 1;
    term_resize(w);
    reset(t);

    struct winsize ws = { t->rows, t->cols, 0, 0 };
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);
    if (pid < 0) { wm_close(w, 1); return NULL; }
    if (pid == 0) {
        signal(SIGPIPE, SIG_DFL);
        signal(SIGCHLD, SIG_DFL);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        unsetenv("SDE_DEMO");
        if (cwd && chdir(cwd)) { if (chdir(getenv("HOME") ? getenv("HOME") : "/")) {} }
        if (cmd) {
            char *full = malloc(strlen(cmd) + 256);
            sprintf(full, "%s\ns=$?\nprintf '\\n\\033[2m[selesai, kode keluar %%d \xE2\x80\x94 tekan Enter untuk menutup]\\033[0m' $s\nread _\n", cmd);
            execl("/bin/sh", "sh", "-c", full, (char *)NULL);
        } else {
            execl("/bin/sh", "-sh", (char *)NULL);
        }
        _exit(127);
    }
    t->fd = fd;
    t->pid = pid;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    update_title(w);
    wm_focus(w);
    return w;
}
