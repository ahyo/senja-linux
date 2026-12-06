/* wltest - klien Wayland kecil untuk menguji compositor sde.
 *
 *   wltest           jendela dengan bingkai dari Senja (xdg-decoration server-side)
 *   wltest --csd     jendela menggambar title bar sendiri (seperti GTK)
 *
 * Tombol: p = popup (menu dengan grab), c = salin teks ke clipboard,
 *         v = tempel (baca clipboard), m = maximize, q = keluar.
 * Semua event dicetak ke stderr agar bisa diperiksa lewat serial.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <linux/input-event-codes.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

static struct wl_display *dpy;
static struct wl_compositor *comp;
static struct wl_subcompositor *subcomp;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *wmb;
static struct zxdg_decoration_manager_v1 *decom;
static struct wl_data_device_manager *ddm;
static struct wl_data_device *ddev;
static struct wl_pointer *ptr;
static struct wl_keyboard *kbd;

static struct wl_surface *surf, *sub_surf, *cur_surf, *pop_surf;
static struct wl_subsurface *sub;
static struct xdg_surface *xsurf, *pop_xsurf;
static struct xdg_toplevel *top;
static struct xdg_popup *popup;
static struct wl_data_offer *sel_offer;
static struct wl_data_source *src;

static int csd, W = 420, H = 300, cfg_w, cfg_h, configured, running = 1, maximized, activated;
static int frames, need_draw = 1, frame_pending;
static double px_, py_;
static uint32_t last_serial, mods;
static const int TB = 32;   /* title bar CSD */

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

typedef struct { void *m; size_t n; } Map;
static void buf_release(void *d, struct wl_buffer *b);
static const struct wl_buffer_listener buf_l = { buf_release };

static struct wl_buffer *make_buffer(int w, int h, uint32_t **px)
{
    int stride = w * 4, size = stride * h;
    int fd = memfd_create("wltest", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, size) < 0) { perror("memfd"); exit(1); }
    void *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (m == MAP_FAILED) { perror("mmap"); exit(1); }
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
    struct wl_buffer *b = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    Map *mp = malloc(sizeof *mp);
    mp->m = m; mp->n = size;
    wl_buffer_add_listener(b, &buf_l, mp);
    *px = m;
    return b;
}

static void buf_release(void *d, struct wl_buffer *b)
{
    Map *mp = d;
    munmap(mp->m, mp->n);
    free(mp);
    wl_buffer_destroy(b);
}

static void fill(uint32_t *p, int w, int x0, int y0, int bw, int bh, uint32_t c, int H_)
{
    for (int y = y0; y < y0 + bh && y < H_; y++)
        for (int x = x0; x < x0 + bw && x < w; x++)
            if (x >= 0 && y >= 0) p[y * w + x] = c;
}

static void frame_cb(void *d, struct wl_callback *cb, uint32_t t);
static const struct wl_callback_listener frame_l = { frame_cb };

static void draw(void)
{
    if (!configured) return;
    int w = W, h = H;
    uint32_t *p;
    struct wl_buffer *b = make_buffer(w, h, &p);
    double t = now();
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t r = x * 255 / w, g = y * 255 / h, bl = 160;
            p[y * w + x] = 0xFF000000u | r << 16 | g << 8 | bl;
        }
    /* bar bergerak: tanda frame callback berjalan */
    int bx = (int)((t * 120)) % (w > 40 ? w - 40 : 1);
    fill(p, w, bx, h - 24, 40, 16, 0xFFFFFFFFu, h);
    /* sudut kanan bawah semi-transparan (uji alpha premultiplied) */
    fill(p, w, w - 60, h - 60, 50, 50, 0x80400000u, h);
    if (csd) {
        fill(p, w, 0, 0, w, TB, activated ? 0xFF303844u : 0xFF808890u, h);
        fill(p, w, w - TB + 8, 8, TB - 16, TB - 16, 0xFFE05050u, h);   /* tombol tutup */
        fill(p, w, w - 16, h - 16, 16, 16, 0xFF202020u, h);            /* pegangan resize */
    }
    wl_surface_attach(surf, b, 0, 0);
    wl_surface_damage_buffer(surf, 0, 0, w, h);
    struct wl_callback *cb = wl_surface_frame(surf);
    wl_callback_add_listener(cb, &frame_l, NULL);
    frame_pending = 1;
    wl_surface_commit(surf);
    need_draw = 0;
}

static double fps_t0;
static void frame_cb(void *d, struct wl_callback *cb, uint32_t t)
{
    wl_callback_destroy(cb);
    frame_pending = 0;
    frames++;
    double n = now();
    if (n - fps_t0 >= 3) { fprintf(stderr, "wltest: fps %.1f\n", frames / (n - fps_t0)); frames = 0; fps_t0 = n; }
    need_draw = 1;
}

/* ---------------------------------------------------------------- subsurface & kursor */
static void setup_extras(void)
{
    uint32_t *p;
    sub_surf = wl_compositor_create_surface(comp);
    sub = wl_subcompositor_get_subsurface(subcomp, sub_surf, surf);
    wl_subsurface_set_position(sub, 20, (csd ? TB : 0) + 20);
    wl_subsurface_set_desync(sub);
    struct wl_buffer *b = make_buffer(60, 40, &p);
    for (int i = 0; i < 60 * 40; i++) p[i] = 0xFF20C040u;
    wl_surface_attach(sub_surf, b, 0, 0);
    wl_surface_commit(sub_surf);

    cur_surf = wl_compositor_create_surface(comp);
    b = make_buffer(12, 12, &p);
    for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) p[y * 12 + x] = (x + y < 12) ? 0xFFFF2020u : 0;
    wl_surface_attach(cur_surf, b, 0, 0);
    wl_surface_commit(cur_surf);
}

/* ---------------------------------------------------------------- popup */
static void pop_configure(void *d, struct xdg_popup *p, int32_t x, int32_t y, int32_t w, int32_t h)
{ fprintf(stderr, "wltest: popup configure %d,%d %dx%d\n", x, y, w, h); }
static void close_popup(void)
{
    if (!popup) return;
    xdg_popup_destroy(popup); xdg_surface_destroy(pop_xsurf); wl_surface_destroy(pop_surf);
    popup = NULL; pop_xsurf = NULL; pop_surf = NULL;
}
static void pop_done(void *d, struct xdg_popup *p) { fprintf(stderr, "wltest: popup_done\n"); close_popup(); }
static void pop_repos(void *d, struct xdg_popup *p, uint32_t t) {}
static const struct xdg_popup_listener pop_l = { pop_configure, pop_done, pop_repos };

static void pop_xconf(void *d, struct xdg_surface *xs, uint32_t sr)
{
    xdg_surface_ack_configure(xs, sr);
    uint32_t *p;
    struct wl_buffer *b = make_buffer(140, 90, &p);
    for (int y = 0; y < 90; y++) for (int x = 0; x < 140; x++)
        p[y * 140 + x] = (y % 30 < 28) ? 0xFFF8F8F8u : 0xFFC0C0C0u;
    wl_surface_attach(pop_surf, b, 0, 0);
    wl_surface_commit(pop_surf);
}
static const struct xdg_surface_listener pop_xs_l = { pop_xconf };

static void open_popup(void)
{
    if (popup) return;
    struct xdg_positioner *pos = xdg_wm_base_create_positioner(wmb);
    xdg_positioner_set_size(pos, 140, 90);
    xdg_positioner_set_anchor_rect(pos, (int)px_, (int)py_, 1, 1);
    xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
    xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
    pop_surf = wl_compositor_create_surface(comp);
    pop_xsurf = xdg_wm_base_get_xdg_surface(wmb, pop_surf);
    xdg_surface_add_listener(pop_xsurf, &pop_xs_l, NULL);
    popup = xdg_surface_get_popup(pop_xsurf, xsurf, pos);
    xdg_popup_add_listener(popup, &pop_l, NULL);
    xdg_popup_grab(popup, seat, last_serial);
    xdg_positioner_destroy(pos);
    wl_surface_commit(pop_surf);
}

/* ---------------------------------------------------------------- clipboard */
static void src_target(void *d, struct wl_data_source *s, const char *m) {}
static void src_send(void *d, struct wl_data_source *s, const char *mime, int32_t fd)
{
    const char *t = "halo dari wltest";
    if (write(fd, t, strlen(t)) < 0) perror("write");
    close(fd);
    fprintf(stderr, "wltest: kirim clipboard (%s)\n", mime);
}
static void src_cancel(void *d, struct wl_data_source *s) { fprintf(stderr, "wltest: clipboard diganti\n"); wl_data_source_destroy(s); if (src == s) src = NULL; }
static void src_x(void *d, struct wl_data_source *s) {}
static void src_act(void *d, struct wl_data_source *s, uint32_t a) {}
static const struct wl_data_source_listener src_l = { src_target, src_send, src_cancel, src_x, src_x, src_act };

static void offer_offer(void *d, struct wl_data_offer *o, const char *m) { fprintf(stderr, "wltest: offer mime %s\n", m); }
static void offer_x(void *d, struct wl_data_offer *o, uint32_t a) {}
static const struct wl_data_offer_listener offer_l = { offer_offer, offer_x, offer_x };

static void dd_offer(void *d, struct wl_data_device *dd, struct wl_data_offer *o) { wl_data_offer_add_listener(o, &offer_l, NULL); }
static void dd_enter(void *d, struct wl_data_device *dd, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o) {}
static void dd_leave(void *d, struct wl_data_device *dd) {}
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void dd_drop(void *d, struct wl_data_device *dd) {}
static void dd_sel(void *d, struct wl_data_device *dd, struct wl_data_offer *o)
{
    if (sel_offer && sel_offer != o) wl_data_offer_destroy(sel_offer);
    sel_offer = o;
    fprintf(stderr, "wltest: selection %s\n", o ? "ada" : "kosong");
}
static const struct wl_data_device_listener dd_l = { dd_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_sel };

static void paste(void)
{
    if (!sel_offer) { fprintf(stderr, "wltest: tempel: clipboard kosong\n"); return; }
    int p[2];
    if (pipe(p) < 0) return;
    wl_data_offer_receive(sel_offer, "text/plain;charset=utf-8", p[1]);
    close(p[1]);
    wl_display_flush(dpy);
    char buf[512]; int n = 0, k;
    struct pollfd pf = { p[0], POLLIN, 0 };
    while (n < (int)sizeof buf - 1 && poll(&pf, 1, 2000) > 0 && (k = read(p[0], buf + n, sizeof buf - 1 - n)) > 0) n += k;
    buf[n] = 0;
    close(p[0]);
    fprintf(stderr, "wltest: tempel \"%s\"\n", buf);
}

static void copy(void)
{
    src = wl_data_device_manager_create_data_source(ddm);
    wl_data_source_add_listener(src, &src_l, NULL);
    wl_data_source_offer(src, "text/plain;charset=utf-8");
    wl_data_source_offer(src, "text/plain");
    wl_data_device_set_selection(ddev, src, last_serial);
    fprintf(stderr, "wltest: salin\n");
}

/* ---------------------------------------------------------------- input */
static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y)
{
    px_ = wl_fixed_to_double(x); py_ = wl_fixed_to_double(y);
    fprintf(stderr, "wltest: pointer masuk %s %.0f,%.0f\n", sf == surf ? "jendela" : sf == sub_surf ? "sub" : "popup", px_, py_);
    wl_pointer_set_cursor(p, s, cur_surf, 0, 0);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf) { fprintf(stderr, "wltest: pointer keluar\n"); }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { px_ = wl_fixed_to_double(x); py_ = wl_fixed_to_double(y); }
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{
    last_serial = s;
    fprintf(stderr, "wltest: tombol %s %s di %.0f,%.0f\n", b == BTN_LEFT ? "kiri" : b == BTN_RIGHT ? "kanan" : "tengah",
            st ? "tekan" : "lepas", px_, py_);
    if (!st) return;
    if (b == BTN_RIGHT) { open_popup(); return; }
    if (csd && b == BTN_LEFT) {
        if (py_ < TB && px_ > W - TB) { running = 0; return; }
        if (py_ < TB) xdg_toplevel_move(top, seat, s);
        else if (px_ > W - 16 && py_ > H - 16) xdg_toplevel_resize(top, seat, s, XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
    }
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v)
{ fprintf(stderr, "wltest: scroll %s %.1f\n", a ? "h" : "v", wl_fixed_to_double(v)); }
static void p_frame(void *d, struct wl_pointer *p) {}
static void p_src(void *d, struct wl_pointer *p, uint32_t s) {}
static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) {}
static void p_disc(void *d, struct wl_pointer *p, uint32_t a, int32_t v) {}
static const struct wl_pointer_listener ptr_l = { p_enter, p_leave, p_motion, p_button, p_axis, p_frame, p_src, p_stop, p_disc };

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t size)
{
    char *m = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (m != MAP_FAILED) {
        fprintf(stderr, "wltest: keymap %u byte, %s\n", size, strstr(m, "xkb_keymap") ? "valid" : "RUSAK");
        munmap(m, size);
    }
    close(fd);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf, struct wl_array *keys)
{ fprintf(stderr, "wltest: keyboard fokus (%s)\n", sf == surf ? "jendela" : "popup"); }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf) { fprintf(stderr, "wltest: keyboard lepas\n"); }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st)
{
    last_serial = s;
    fprintf(stderr, "wltest: key %u %s mods=%u\n", key, st ? "tekan" : "lepas", mods);
    if (!st) return;
    switch (key) {
    case KEY_Q: running = 0; break;
    case KEY_P: open_popup(); break;
    case KEY_C: copy(); break;
    case KEY_V: paste(); break;
    case KEY_M: if (maximized) xdg_toplevel_unset_maximized(top); else xdg_toplevel_set_maximized(top); break;
    case KEY_ESC: close_popup(); break;
    }
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp)
{ mods = dep | lock << 8; fprintf(stderr, "wltest: mods dep=%u lock=%u\n", dep, lock); }
static void k_rep(void *d, struct wl_keyboard *k, int32_t r, int32_t del) { fprintf(stderr, "wltest: repeat %d/%d\n", r, del); }
static const struct wl_keyboard_listener kbd_l = { k_keymap, k_enter, k_leave, k_key, k_mods, k_rep };

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !ptr) { ptr = wl_seat_get_pointer(s); wl_pointer_add_listener(ptr, &ptr_l, NULL); }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !kbd) { kbd = wl_seat_get_keyboard(s); wl_keyboard_add_listener(kbd, &kbd_l, NULL); }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) {}
static const struct wl_seat_listener seat_l = { seat_caps, seat_name };

/* ---------------------------------------------------------------- xdg */
static void wmb_ping(void *d, struct xdg_wm_base *b, uint32_t s) { xdg_wm_base_pong(b, s); }
static const struct xdg_wm_base_listener wmb_l = { wmb_ping };

static void xs_conf(void *d, struct xdg_surface *xs, uint32_t sr)
{
    xdg_surface_ack_configure(xs, sr);
    if (cfg_w > 0 && cfg_h > 0) { W = cfg_w; H = cfg_h; }
    if (!configured) fprintf(stderr, "wltest: SIAP %dx%d (%s)\n", W, H, csd ? "csd" : "ssd");
    configured = 1;
    if (csd) xdg_surface_set_window_geometry(xs, 0, 0, W, H);
    if (!frame_pending) draw(); else need_draw = 1;
}
static const struct xdg_surface_listener xs_l = { xs_conf };

static void tl_conf(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *st)
{
    cfg_w = w; cfg_h = h;
    maximized = activated = 0;
    uint32_t *v;
    wl_array_for_each(v, st) { if (*v == XDG_TOPLEVEL_STATE_MAXIMIZED) maximized = 1; if (*v == XDG_TOPLEVEL_STATE_ACTIVATED) activated = 1; }
    fprintf(stderr, "wltest: configure %dx%d%s%s\n", w, h, maximized ? " max" : "", activated ? " aktif" : "");
}
static void tl_close(void *d, struct xdg_toplevel *t) { fprintf(stderr, "wltest: diminta tutup\n"); running = 0; }
static void tl_bounds(void *d, struct xdg_toplevel *t, int32_t w, int32_t h) {}
static void tl_caps(void *d, struct xdg_toplevel *t, struct wl_array *c) {}
static const struct xdg_toplevel_listener tl_l = { tl_conf, tl_close, tl_bounds, tl_caps };

static void deco_conf(void *d, struct zxdg_toplevel_decoration_v1 *dc, uint32_t mode)
{ fprintf(stderr, "wltest: dekorasi %s\n", mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE ? "server" : "klien"); }
static const struct zxdg_toplevel_decoration_v1_listener deco_l = { deco_conf };

static void out_geo(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sp, const char *mk, const char *md, int32_t tr)
{ fprintf(stderr, "wltest: output %s %s %dx%dmm\n", mk, md, pw, ph); }
static void out_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) { fprintf(stderr, "wltest: mode %dx%d@%d\n", w, h, r); }
static void out_done(void *d, struct wl_output *o) {}
static void out_scale(void *d, struct wl_output *o, int32_t s) { fprintf(stderr, "wltest: scale %d\n", s); }
static void out_name(void *d, struct wl_output *o, const char *n) {}
static const struct wl_output_listener out_l = { out_geo, out_mode, out_done, out_scale, out_name, out_name };

static void reg_global(void *d, struct wl_registry *r, uint32_t id, const char *iface, uint32_t ver)
{
#define MIN(a, b) ((a) < (b) ? (a) : (b))
    fprintf(stderr, "wltest: global %s v%u\n", iface, ver);
    if (!strcmp(iface, "wl_compositor")) comp = wl_registry_bind(r, id, &wl_compositor_interface, MIN(ver, 4));
    else if (!strcmp(iface, "wl_subcompositor")) subcomp = wl_registry_bind(r, id, &wl_subcompositor_interface, 1);
    else if (!strcmp(iface, "wl_shm")) shm = wl_registry_bind(r, id, &wl_shm_interface, 1);
    else if (!strcmp(iface, "wl_seat")) { seat = wl_registry_bind(r, id, &wl_seat_interface, MIN(ver, 7)); wl_seat_add_listener(seat, &seat_l, NULL); }
    else if (!strcmp(iface, "xdg_wm_base")) { wmb = wl_registry_bind(r, id, &xdg_wm_base_interface, MIN(ver, 3)); xdg_wm_base_add_listener(wmb, &wmb_l, NULL); }
    else if (!strcmp(iface, "zxdg_decoration_manager_v1")) decom = wl_registry_bind(r, id, &zxdg_decoration_manager_v1_interface, 1);
    else if (!strcmp(iface, "wl_data_device_manager")) ddm = wl_registry_bind(r, id, &wl_data_device_manager_interface, MIN(ver, 3));
    else if (!strcmp(iface, "wl_output")) { struct wl_output *o = wl_registry_bind(r, id, &wl_output_interface, MIN(ver, 4)); wl_output_add_listener(o, &out_l, NULL); }
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t id) {}
static const struct wl_registry_listener reg_l = { reg_global, reg_remove };

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--csd")) csd = 1;
    dpy = wl_display_connect(NULL);
    if (!dpy) { fprintf(stderr, "wltest: tidak bisa terhubung ke compositor (WAYLAND_DISPLAY=%s)\n", getenv("WAYLAND_DISPLAY")); return 1; }
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_l, NULL);
    wl_display_roundtrip(dpy);
    if (!comp || !shm || !wmb || !seat) { fprintf(stderr, "wltest: global wajib tidak ada\n"); return 1; }
    wl_display_roundtrip(dpy);
    if (ddm) { ddev = wl_data_device_manager_get_data_device(ddm, seat); wl_data_device_add_listener(ddev, &dd_l, NULL); }

    surf = wl_compositor_create_surface(comp);
    xsurf = xdg_wm_base_get_xdg_surface(wmb, surf);
    xdg_surface_add_listener(xsurf, &xs_l, NULL);
    top = xdg_surface_get_toplevel(xsurf);
    xdg_toplevel_add_listener(top, &tl_l, NULL);
    xdg_toplevel_set_title(top, csd ? "Uji Wayland (CSD)" : "Uji Wayland");
    xdg_toplevel_set_app_id(top, "org.senja.wltest");
    xdg_toplevel_set_min_size(top, 200, 150);
    if (decom && !csd) {
        struct zxdg_toplevel_decoration_v1 *dc = zxdg_decoration_manager_v1_get_toplevel_decoration(decom, top);
        zxdg_toplevel_decoration_v1_add_listener(dc, &deco_l, NULL);
        zxdg_toplevel_decoration_v1_set_mode(dc, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
    wl_surface_commit(surf);
    if (subcomp) setup_extras();
    fps_t0 = now();

    while (running) {
        if (need_draw && !frame_pending && configured) draw();
        wl_display_flush(dpy);
        struct pollfd pf = { wl_display_get_fd(dpy), POLLIN, 0 };
        if (poll(&pf, 1, 1000) < 0 && errno != EINTR) break;
        if (pf.revents & POLLIN) { if (wl_display_dispatch(dpy) < 0) break; }
        else if (pf.revents & (POLLHUP | POLLERR)) break;
        else wl_display_dispatch_pending(dpy);
    }
    int err = wl_display_get_error(dpy);
    if (err) fprintf(stderr, "wltest: error protokol %d\n", err);
    fprintf(stderr, "wltest: selesai\n");
    wl_display_disconnect(dpy);
    return err ? 2 : 0;
}
