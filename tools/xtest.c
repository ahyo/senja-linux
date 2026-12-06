/* xtest - klien uji X11 kecil untuk window manager Xwayland di sde.
 *   xtest            jendela biasa (bingkai Senja)
 *   xtest --nodeco   tanpa dekorasi (_MOTIF_WM_HINTS), geser dengan _NET_WM_MOVERESIZE
 * Tombol: p = menu override-redirect di bawah kursor, q = keluar. Event dicetak ke stdout.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>

static xcb_connection_t *c;
static xcb_atom_t atom(const char *n)
{
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, strlen(n), n), NULL);
    xcb_atom_t a = r ? r->atom : 0;
    free(r);
    return a;
}

int main(int argc, char **argv)
{
    int nodeco = argc > 1 && !strcmp(argv[1], "--nodeco");
    c = xcb_connect(NULL, NULL);
    if (xcb_connection_has_error(c)) { fprintf(stderr, "xtest: tidak bisa tersambung ke X\n"); return 1; }
    xcb_screen_t *s = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t w = xcb_generate_id(c), menu = 0;
    uint32_t ev = XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_BUTTON_PRESS |
                   XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE;
    uint32_t v[2] = { 0x3B6EA5, ev };
    xcb_create_window(c, XCB_COPY_FROM_PARENT, w, s->root, 100, 100, 480, 300, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      s->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, v);
    const char *title = nodeco ? "Uji X11 tanpa bingkai" : "Uji X11";
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, strlen(title), title);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8, 15, "xtest\0Xtest-x11");
    xcb_atom_t proto = atom("WM_PROTOCOLS"), del = atom("WM_DELETE_WINDOW");
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, proto, XCB_ATOM_ATOM, 32, 1, &del);
    if (nodeco) {
        uint32_t mh[5] = { 2, 0, 0, 0, 0 };
        xcb_atom_t m = atom("_MOTIF_WM_HINTS");
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, m, m, 32, 5, mh);
    }
    xcb_atom_t moveresize = atom("_NET_WM_MOVERESIZE");
    xcb_gcontext_t gc = xcb_generate_id(c);
    uint32_t gv[1] = { 0xF5A623 };
    xcb_create_gc(c, gc, w, XCB_GC_FOREGROUND, gv);
    xcb_map_window(c, w);
    xcb_flush(c);
    printf("SIAP\n"); fflush(stdout);

    xcb_generic_event_t *e;
    int ww = 480, wh = 300;
    while ((e = xcb_wait_for_event(c))) {
        switch (e->response_type & 0x7F) {
        case XCB_EXPOSE: {
            xcb_rectangle_t r[2] = { { 20, 20, (uint16_t)(ww - 40), 40 }, { 20, (int16_t)(wh - 60), 120, 40 } };
            xcb_poly_fill_rectangle(c, ((xcb_expose_event_t *)e)->window, gc, ((xcb_expose_event_t *)e)->window == w ? 2 : 1, r);
            break;
        }
        case XCB_CONFIGURE_NOTIFY: {
            xcb_configure_notify_event_t *ce = (void *)e;
            if (ce->window == w) {
                if (ce->width != ww || ce->height != wh) printf("UKURAN %dx%d\n", ce->width, ce->height);
                ww = ce->width; wh = ce->height;
                printf("POSISI %d,%d\n", ce->x, ce->y);
            }
            break;
        }
        case XCB_FOCUS_IN: printf("FOKUS\n"); break;
        case XCB_FOCUS_OUT: printf("FOKUS-LEPAS\n"); break;
        case XCB_KEY_PRESS: {
            xcb_key_press_event_t *k = (void *)e;
            printf("TOMBOL %d state=%d\n", k->detail, k->state);
            if (k->detail == 24) { free(e); goto out; }                       /* q */
            if (k->detail == 33 && !menu) {                                   /* p */
                menu = xcb_generate_id(c);
                uint32_t mv[3] = { 0xFFFFFF, 1, XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_BUTTON_PRESS };
                xcb_create_window(c, XCB_COPY_FROM_PARENT, menu, s->root, k->root_x, k->root_y, 160, 120, 0,
                                  XCB_WINDOW_CLASS_INPUT_OUTPUT, s->root_visual,
                                  XCB_CW_BACK_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, mv);
                xcb_map_window(c, menu);
                printf("MENU %d,%d\n", k->root_x, k->root_y);
            }
            break;
        }
        case XCB_BUTTON_PRESS: {
            xcb_button_press_event_t *b = (void *)e;
            printf("KLIK %d di %d,%d (root %d,%d)%s\n", b->detail, b->event_x, b->event_y, b->root_x, b->root_y,
                   b->event == menu ? " menu" : "");
            if (b->event == menu) { xcb_destroy_window(c, menu); menu = 0; }
            else if (menu) { xcb_destroy_window(c, menu); menu = 0; }
            else if (nodeco && b->detail == 1 && b->event_y < 60) {          /* "title bar" sendiri */
                xcb_ungrab_pointer(c, XCB_CURRENT_TIME);
                xcb_client_message_event_t m = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = w,
                                                 .type = moveresize };
                m.data.data32[0] = b->root_x; m.data.data32[1] = b->root_y; m.data.data32[2] = 8;
                m.data.data32[3] = 1; m.data.data32[4] = 1;
                xcb_send_event(c, 0, s->root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                               (const char *)&m);
                printf("GESER\n");
            }
            break;
        }
        case XCB_CLIENT_MESSAGE: {
            xcb_client_message_event_t *m = (void *)e;
            if (m->type == proto && m->data.data32[0] == del) { printf("TUTUP\n"); free(e); goto out; }
            break;
        }
        }
        fflush(stdout);
        xcb_flush(c);
        free(e);
    }
out:
    xcb_disconnect(c);
    return 0;
}
