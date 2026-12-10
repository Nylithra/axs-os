#ifdef AXSDE_X11  /* yalnızca Linux Mint (X11) derlemesi */
/* AxsDE - Linux Mint oturumu: X11 pencere yöneticisi ve birleştirici
 *
 * AxsOS'ta AxsDE ekran kartına (DRM) doğrudan çizer. Linux Mint'te ise X sunucusunun
 * üzerinde gerçek bir pencere yöneticisi + birleştirici (compositor) olarak çalışır:
 *
 *  - Bütün üst düzey pencereler Composite ile ekran dışına yönlendirilir; her X
 *    uygulamasının içeriği (Damage ile değişen bölgeler) AxsDE penceresinin içerik
 *    yüzeyine kopyalanır ve AxsDE kendi başlık çubuğu, gölgesi, köşeleriyle çizer.
 *  - Çıktı, birleştirme katmanı penceresine (Composite Overlay Window) MIT-SHM ile yazılır;
 *    o pencere girdiyi geçirir (boş girdi şekli).
 *  - X pencereleri ekranda çizildikleri yerde durur ve z sırası AxsDE'ninkiyle aynıdır,
 *    böylece fare ve klavye doğrudan uygulamaya gider (tam uyumluluk, ek gecikme yok).
 *  - Üst çubuk, dock, başlık çubukları, AxsDE'nin kendi uygulamaları için görünmez
 *    (InputOnly) girdi pencereleri vardır; oradaki olaylar AxsDE'ye gelir.
 *  - ICCCM/EWMH: başlık, sınıf, WM_DELETE_WINDOW, iletişim kutuları, tam ekran,
 *    büyütme, _NET_WM_MOVERESIZE (kendi başlığını çizen GTK uygulamaları), açılır
 *    menüler (override-redirect), pano (CLIPBOARD).
 */
#define _GNU_SOURCE
#include "axsde.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <xcb/xcb.h>
#include <xcb/composite.h>
#include <xcb/damage.h>
#include <xcb/shm.h>
#include <xcb/xfixes.h>
#include <xcb/shape.h>
#include <xcb/xcb_icccm.h>
#include <xcb/xcb_cursor.h>

#include <security/pam_appl.h>
#include <librsvg/rsvg.h>

int axsde_x11 = 1;
int SCREEN_W, SCREEN_H;

static xcb_connection_t *X;
static xcb_screen_t *scr;
static xcb_window_t root, cow, wcheck;
static xcb_gcontext_t gc;
static uint8_t damage_ev;
static xcb_cursor_context_t *curctx;
static xcb_cursor_t cur_arrow, cur_corner;
static int dbg;

/* MIT-SHM: çıkış (ekran) ve giriş (pencere içerikleri) */
static xcb_shm_seg_t oseg, iseg;
static uint32_t *omem, *imem;
static size_t isize;

/* atomlar */
enum {
    A_WM_PROTOCOLS, A_WM_DELETE_WINDOW, A_WM_TAKE_FOCUS, A_WM_STATE, A_WM_CHANGE_STATE,
    A_WM_CLASS, A_WM_NAME, A_UTF8_STRING, A_MOTIF_WM_HINTS, A_CLIPBOARD, A_TARGETS, A_TEXT, A_STRING,
    A_NET_SUPPORTED, A_NET_SUPPORTING_WM_CHECK, A_NET_WM_NAME, A_NET_CLIENT_LIST, A_NET_CLIENT_LIST_STACKING,
    A_NET_ACTIVE_WINDOW, A_NET_WM_STATE, A_NET_WM_STATE_FULLSCREEN, A_NET_WM_STATE_MAXIMIZED_VERT,
    A_NET_WM_STATE_MAXIMIZED_HORZ, A_NET_WM_STATE_HIDDEN, A_NET_WM_STATE_FOCUSED, A_NET_CLOSE_WINDOW,
    A_NET_WM_MOVERESIZE, A_NET_WM_WINDOW_TYPE, A_NET_WM_WINDOW_TYPE_DOCK, A_NET_WM_WINDOW_TYPE_DESKTOP,
    A_NET_WM_WINDOW_TYPE_NOTIFICATION, A_NET_WM_WINDOW_TYPE_SPLASH, A_NET_WM_WINDOW_TYPE_DIALOG,
    A_NET_WM_WINDOW_TYPE_TOOLTIP, A_NET_WM_WINDOW_TYPE_DROPDOWN_MENU, A_NET_WM_WINDOW_TYPE_POPUP_MENU,
    A_NET_WM_WINDOW_TYPE_COMBO, A_NET_WM_WINDOW_TYPE_DND, A_NET_FRAME_EXTENTS, A_NET_REQUEST_FRAME_EXTENTS,
    A_NET_WORKAREA, A_NET_NUMBER_OF_DESKTOPS, A_NET_CURRENT_DESKTOP, A_NET_DESKTOP_GEOMETRY, A_NET_WM_PID,
    A_NET_WM_DESKTOP, A_NET_WM_ALLOWED_ACTIONS, A_GTK_FRAME_EXTENTS, A_AXSDE_PANO, A_NET_WM_CM_S0, A_COUNT
};
static const char *ATOM_NAMES[A_COUNT] = {
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "WM_TAKE_FOCUS", "WM_STATE", "WM_CHANGE_STATE",
    "WM_CLASS", "WM_NAME", "UTF8_STRING", "_MOTIF_WM_HINTS", "CLIPBOARD", "TARGETS", "TEXT", "STRING",
    "_NET_SUPPORTED", "_NET_SUPPORTING_WM_CHECK", "_NET_WM_NAME", "_NET_CLIENT_LIST", "_NET_CLIENT_LIST_STACKING",
    "_NET_ACTIVE_WINDOW", "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN", "_NET_WM_STATE_MAXIMIZED_VERT",
    "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_HIDDEN", "_NET_WM_STATE_FOCUSED", "_NET_CLOSE_WINDOW",
    "_NET_WM_MOVERESIZE", "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DOCK", "_NET_WM_WINDOW_TYPE_DESKTOP",
    "_NET_WM_WINDOW_TYPE_NOTIFICATION", "_NET_WM_WINDOW_TYPE_SPLASH", "_NET_WM_WINDOW_TYPE_DIALOG",
    "_NET_WM_WINDOW_TYPE_TOOLTIP", "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU", "_NET_WM_WINDOW_TYPE_POPUP_MENU",
    "_NET_WM_WINDOW_TYPE_COMBO", "_NET_WM_WINDOW_TYPE_DND", "_NET_FRAME_EXTENTS", "_NET_REQUEST_FRAME_EXTENTS",
    "_NET_WORKAREA", "_NET_NUMBER_OF_DESKTOPS", "_NET_CURRENT_DESKTOP", "_NET_DESKTOP_GEOMETRY", "_NET_WM_PID",
    "_NET_WM_DESKTOP", "_NET_WM_ALLOWED_ACTIONS", "_GTK_FRAME_EXTENTS", "_AXSDE_PANO", "_NET_WM_CM_S0",
};
static xcb_atom_t A[A_COUNT];

/* ------------------------------------------------------------------ */
/* İstemci pencereleri                                                 */
/* ------------------------------------------------------------------ */

typedef struct Cli {
    xcb_window_t id;
    Win *win;                /* yönetilen AxsDE penceresi; NULL = üst katman (menü, ipucu...) */
    int overlay;             /* override-redirect ya da dock/bildirim: çerçevesiz, en üstte */
    int mapped, depth;
    int x, y, w, h;          /* X'teki gerçek geometri */
    xcb_pixmap_t pix;        /* Composite ile adlandırılmış içerik pikselleri */
    xcb_damage_damage_t dmg;
    Surf surf;               /* üst katman pencereleri için içerik */
    Rect pend;               /* alınacak değişen bölge (pencere koordinatı) */
    int need_full;
    xcb_window_t tin, grip;  /* başlık çubuğu ve sağ-alt köşe girdi pencereleri */
    Rect tin_r, grip_r;
    int tin_m, grip_m;
    int can_delete, take_focus, no_input;
    xcb_window_t transient;
    char wmclass[64], wminst[64];
    int closing;             /* WM_DELETE gönderildi */
} Cli;

#define MAX_CLI 256
static Cli *clis[MAX_CLI];
static int ncli;

/* AxsDE'nin kendi girdi pencereleri */
static xcb_window_t in_desk, in_bar, in_dock, in_modal, in_notif[4];
static Rect bar_r, dock_r, modal_r, notif_r[4];
static int bar_m, dock_m, modal_m, notif_m[4];
typedef struct { xcb_window_t in; Rect last; int mapped; } IWin;

/* eşitleme önbelleği */
static xcb_window_t last_stack[600];
static int nlast_stack;
static xcb_window_t last_focus = 1;
static int stack_dirty = 1;

/* _NET_WM_MOVERESIZE ile başlayan taşıma/boyutlandırma */
static struct { int on; Win *w; int dir, sx, sy; Rect start; } mr;

static int is_ours(xcb_window_t w)
{
    if (w == root || w == cow || w == wcheck || w == in_desk || w == in_bar || w == in_dock || w == in_modal)
        return 1;
    for (int i = 0; i < 4; i++)
        if (w == in_notif[i])
            return 1;
    for (int i = 0; i < ncli; i++)
        if (clis[i]->tin == w || clis[i]->grip == w)
            return 1;
    Win **ws;
    int n = wm_list(&ws);
    for (int i = 0; i < n; i++)
        if (ws[i]->app != &APP_XWIN && ws[i]->plat && ((IWin *)ws[i]->plat)->in == w)
            return 1;
    return 0;
}

static Cli *cli_find(xcb_window_t id)
{
    for (int i = 0; i < ncli; i++)
        if (clis[i]->id == id)
            return clis[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Yardımcılar                                                         */
/* ------------------------------------------------------------------ */

static xcb_window_t make_input(int x, int y, int w, int h, xcb_cursor_t cursor)
{
    xcb_window_t id = xcb_generate_id(X);
    uint32_t mask = XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK | (cursor ? XCB_CW_CURSOR : 0);
    uint32_t vals[3] = { 1, XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE |
                             XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_KEY_PRESS |
                             XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_LEAVE_WINDOW, cursor };
    xcb_create_window(X, 0, id, root, (int16_t)x, (int16_t)y, (uint16_t)maxi(w, 1), (uint16_t)maxi(h, 1), 0,
                      XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, mask, vals);
    return id;
}

/* girdi penceresini yerleştir; yalnızca değişince X'e istek gider */
static void place(xcb_window_t id, Rect r, int show, Rect *cache, int *mapped)
{
    if (!show) {
        if (*mapped) {
            xcb_unmap_window(X, id);
            *mapped = 0;
            stack_dirty = 1;
        }
        return;
    }
    if (memcmp(cache, &r, sizeof r)) {
        uint32_t v[4] = { (uint32_t)r.x, (uint32_t)r.y, (uint32_t)maxi(r.w, 1), (uint32_t)maxi(r.h, 1) };
        xcb_configure_window(X, id, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
                             XCB_CONFIG_WINDOW_HEIGHT, v);
        *cache = r;
    }
    if (!*mapped) {
        xcb_map_window(X, id);
        *mapped = 1;
        stack_dirty = 1;
    }
}

static void get_text(xcb_window_t w, xcb_atom_t prop, char *out, size_t n)
{
    out[0] = 0;
    xcb_get_property_reply_t *r = xcb_get_property_reply(X,
        xcb_get_property(X, 0, w, prop, XCB_GET_PROPERTY_TYPE_ANY, 0, 1024), NULL);
    if (!r)
        return;
    int len = xcb_get_property_value_length(r);
    if (len > 0 && r->format == 8)
        snprintf(out, n, "%.*s", len, (char *)xcb_get_property_value(r));
    free(r);
}

static int get_atoms(xcb_window_t w, xcb_atom_t prop, xcb_atom_t *out, int max)
{
    xcb_get_property_reply_t *r = xcb_get_property_reply(X,
        xcb_get_property(X, 0, w, prop, XCB_ATOM_ATOM, 0, 64), NULL);
    if (!r)
        return 0;
    int n = 0;
    if (r->format == 32) {
        n = mini(xcb_get_property_value_length(r) / 4, max);
        memcpy(out, xcb_get_property_value(r), (size_t)n * 4);
    }
    free(r);
    return n;
}

static void set_atoms(xcb_window_t w, xcb_atom_t prop, const xcb_atom_t *v, int n)
{
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, w, prop, XCB_ATOM_ATOM, 32, (uint32_t)n, v);
}

static void set_cardinals(xcb_window_t w, xcb_atom_t prop, const uint32_t *v, int n)
{
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, w, prop, XCB_ATOM_CARDINAL, 32, (uint32_t)n, v);
}

static void send_proto(Cli *c, xcb_atom_t what)
{
    xcb_client_message_event_t ev = { 0 };
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = c->id;
    ev.type = A[A_WM_PROTOCOLS];
    ev.data.data32[0] = what;
    ev.data.data32[1] = XCB_CURRENT_TIME;
    xcb_send_event(X, 0, c->id, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
}

static void read_title(Cli *c)
{
    if (!c->win)
        return;
    char t[256];
    get_text(c->id, A[A_NET_WM_NAME], t, sizeof t);
    if (!t[0])
        get_text(c->id, XCB_ATOM_WM_NAME, t, sizeof t);
    if (t[0] && strcmp(t, c->win->title))
        wm_set_title(c->win, t);
}

static void read_protocols(Cli *c)
{
    xcb_atom_t p[16];
    xcb_get_property_reply_t *r = xcb_get_property_reply(X,
        xcb_get_property(X, 0, c->id, A[A_WM_PROTOCOLS], XCB_ATOM_ATOM, 0, 16), NULL);
    c->can_delete = c->take_focus = 0;
    if (r) {
        int n = mini(xcb_get_property_value_length(r) / 4, 16);
        memcpy(p, xcb_get_property_value(r), (size_t)n * 4);
        for (int i = 0; i < n; i++) {
            if (p[i] == A[A_WM_DELETE_WINDOW]) c->can_delete = 1;
            if (p[i] == A[A_WM_TAKE_FOCUS]) c->take_focus = 1;
        }
        free(r);
    }
    xcb_icccm_wm_hints_t h;
    c->no_input = 0;
    if (xcb_icccm_get_wm_hints_reply(X, xcb_icccm_get_wm_hints(X, c->id), &h, NULL))
        if ((h.flags & XCB_ICCCM_WM_HINT_INPUT) && !h.input)
            c->no_input = 1;
}

/* _MOTIF_WM_HINTS: süsleme yok = kendi başlığını çizen pencere */
static int motif_no_decor(xcb_window_t w)
{
    xcb_get_property_reply_t *r = xcb_get_property_reply(X,
        xcb_get_property(X, 0, w, A[A_MOTIF_WM_HINTS], XCB_GET_PROPERTY_TYPE_ANY, 0, 5), NULL);
    int nodec = 0;
    if (r && r->format == 32 && xcb_get_property_value_length(r) >= 12) {
        uint32_t *v = xcb_get_property_value(r);
        if ((v[0] & 2) && v[2] == 0)
            nodec = 1;
    }
    free(r);
    return nodec;
}

static void update_client_list(void)
{
    xcb_window_t ids[MAX_CLI];
    int n = 0;
    for (int i = 0; i < ncli; i++)
        if (clis[i]->win)
            ids[n++] = clis[i]->id;
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, root, A[A_NET_CLIENT_LIST], XCB_ATOM_WINDOW, 32, (uint32_t)n, ids);
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, root, A[A_NET_CLIENT_LIST_STACKING], XCB_ATOM_WINDOW, 32,
                        (uint32_t)n, ids);
}

static void set_net_state(Cli *c)
{
    if (!c->win)
        return;
    xcb_atom_t st[4];
    int n = 0;
    if (c->win->fullscreen) st[n++] = A[A_NET_WM_STATE_FULLSCREEN];
    if (c->win->maximized) {
        st[n++] = A[A_NET_WM_STATE_MAXIMIZED_VERT];
        st[n++] = A[A_NET_WM_STATE_MAXIMIZED_HORZ];
    }
    if (c->win->minimized) st[n++] = A[A_NET_WM_STATE_HIDDEN];
    else if (c->win == wm_focused()) st[n++] = A[A_NET_WM_STATE_FOCUSED];
    set_atoms(c->id, A[A_NET_WM_STATE], st, n);
}

/* ------------------------------------------------------------------ */
/* İçerik: Composite pikselleri → AxsDE yüzeyi                         */
/* ------------------------------------------------------------------ */

static void name_pixmap(Cli *c)
{
    if (c->pix)
        xcb_free_pixmap(X, c->pix);
    c->pix = xcb_generate_id(X);
    xcb_composite_name_window_pixmap(X, c->id, c->pix);
    c->need_full = 1;
}

static void fetch(Cli *c, Rect r)
{
    Surf *dst = c->win ? &c->win->content : &c->surf;
    if (!c->pix || !dst->px)
        return;
    r = rect_isect(r, (Rect){ 0, 0, mini(c->w, dst->w), mini(c->h, dst->h) });
    if (rect_empty(r))
        return;
    int rows_per = (int)(isize / ((size_t)r.w * 4));
    for (int y0 = r.y; y0 < r.y + r.h && rows_per > 0; y0 += rows_per) {
        int rows = mini(rows_per, r.y + r.h - y0);
        xcb_shm_get_image_reply_t *rep = xcb_shm_get_image_reply(X,
            xcb_shm_get_image(X, c->pix, (int16_t)r.x, (int16_t)y0, (uint16_t)r.w, (uint16_t)rows, ~0u,
                              XCB_IMAGE_FORMAT_Z_PIXMAP, iseg, 0), NULL);
        if (!rep)
            return;
        free(rep);
        int argb = c->depth == 32;
        for (int y = 0; y < rows; y++) {
            uint32_t *d = &dst->px[(y0 + y) * dst->stride + r.x];
            const uint32_t *s = imem + (size_t)y * r.w;
            if (argb)
                memcpy(d, s, (size_t)r.w * 4);
            else
                for (int x = 0; x < r.w; x++)
                    d[x] = s[x] | 0xFF000000u;
        }
    }
    if (c->win)
        wm_win_damage(c->win, r);
    else if (c->mapped)
        wm_damage((Rect){ c->x + r.x, c->y + r.y, r.w, r.h });
}

static int fetch_pending(void)
{
    int any = 0;
    for (int i = 0; i < ncli; i++) {
        Cli *c = clis[i];
        if (!c->mapped)
            continue;
        if (c->need_full) {
            c->need_full = 0;
            c->pend = (Rect){ 0, 0, c->w, c->h };
        }
        if (!rect_empty(c->pend)) {
            fetch(c, c->pend);
            c->pend = (Rect){ 0, 0, 0, 0 };
            any = 1;
        }
    }
    return any;
}

/* ------------------------------------------------------------------ */
/* Yönetme                                                             */
/* ------------------------------------------------------------------ */

static AppEntry *entry_for(Cli *c)
{
    for (int i = 0; i < n_apps; i++) {
        AppEntry *e = &APPS[i];
        if (e->builtin)
            continue;
        if (e->wmclass[0] && (!strcasecmp(e->wmclass, c->wmclass) || !strcasecmp(e->wmclass, c->wminst)))
            return e;
    }
    for (int i = 0; i < n_apps; i++) {
        AppEntry *e = &APPS[i];
        if (e->builtin || e->wmclass[0])
            continue;
        const char *id = strrchr(e->id, '.') ? strrchr(e->id, '.') + 1 : e->id;
        if (!strcasecmp(id, c->wminst) || !strcasecmp(id, c->wmclass) || !strcasecmp(e->id, c->wminst))
            return e;
        char b[64];
        const char *ex = e->exec;
        const char *sp = strchr(ex, ' ');
        snprintf(b, sizeof b, "%.*s", sp ? (int)(sp - ex) : (int)strlen(ex), ex);
        const char *base = strrchr(b, '/') ? strrchr(b, '/') + 1 : b;
        if (*base && (!strcasecmp(base, c->wminst) || !strcasecmp(base, c->wmclass)))
            return e;
    }
    return NULL;
}

static void read_class(Cli *c)
{
    xcb_icccm_get_wm_class_reply_t wc;
    if (xcb_icccm_get_wm_class_reply(X, xcb_icccm_get_wm_class(X, c->id), &wc, NULL)) {
        snprintf(c->wminst, sizeof c->wminst, "%s", wc.instance_name ? wc.instance_name : "");
        snprintf(c->wmclass, sizeof c->wmclass, "%s", wc.class_name ? wc.class_name : "");
        xcb_icccm_get_wm_class_reply_wipe(&wc);
    }
}

static Cli *cli_new(xcb_window_t id)
{
    if (ncli >= MAX_CLI)
        return NULL;
    Cli *c = calloc(1, sizeof *c);
    c->id = id;
    clis[ncli++] = c;
    uint32_t ev = XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
    xcb_change_window_attributes(X, id, XCB_CW_EVENT_MASK, &ev);
    c->dmg = xcb_generate_id(X);
    xcb_damage_create(X, c->dmg, id, XCB_DAMAGE_REPORT_LEVEL_BOUNDING_BOX);
    return c;
}

static void cli_free(Cli *c)
{
    for (int i = 0; i < ncli; i++)
        if (clis[i] == c) {
            memmove(&clis[i], &clis[i + 1], sizeof(Cli *) * (size_t)(ncli - i - 1));
            ncli--;
            break;
        }
    if (c->pix)
        xcb_free_pixmap(X, c->pix);
    if (c->tin)
        xcb_destroy_window(X, c->tin);
    if (c->grip)
        xcb_destroy_window(X, c->grip);
    surf_free(&c->surf);
    if (c->mapped && !c->win)
        wm_damage((Rect){ c->x, c->y, c->w, c->h });
    free(c);
    stack_dirty = 1;
}

static void overlay_add(xcb_window_t id, xcb_get_geometry_reply_t *g)
{
    Cli *c = cli_find(id);
    if (!c && !(c = cli_new(id)))
        return;
    c->overlay = 1;
    c->x = g->x;
    c->y = g->y;
    c->w = g->width;
    c->h = g->height;
    c->depth = g->depth;
    c->mapped = 1;
    surf_resize(&c->surf, maxi(c->w, 1), maxi(c->h, 1));
    if (!c->surf.px)
        c->surf = surf_new(maxi(c->w, 1), maxi(c->h, 1));
    name_pixmap(c);
    stack_dirty = 1;
}

static int window_type(xcb_window_t id)
{
    xcb_atom_t t[8];
    int n = get_atoms(id, A[A_NET_WM_WINDOW_TYPE], t, 8);
    for (int i = 0; i < n; i++) {
        if (t[i] == A[A_NET_WM_WINDOW_TYPE_DOCK] || t[i] == A[A_NET_WM_WINDOW_TYPE_DESKTOP] ||
            t[i] == A[A_NET_WM_WINDOW_TYPE_NOTIFICATION] || t[i] == A[A_NET_WM_WINDOW_TYPE_TOOLTIP] ||
            t[i] == A[A_NET_WM_WINDOW_TYPE_DROPDOWN_MENU] || t[i] == A[A_NET_WM_WINDOW_TYPE_POPUP_MENU] ||
            t[i] == A[A_NET_WM_WINDOW_TYPE_COMBO] || t[i] == A[A_NET_WM_WINDOW_TYPE_DND])
            return 2;              /* çerçevesiz üst katman */
        if (t[i] == A[A_NET_WM_WINDOW_TYPE_SPLASH])
            return 3;              /* ortada, çerçevesiz */
        if (t[i] == A[A_NET_WM_WINDOW_TYPE_DIALOG])
            return 1;
    }
    return 0;
}

static void manage(xcb_window_t id)
{
    if (is_ours(id) || (cli_find(id) && cli_find(id)->win))
        return;
    xcb_get_window_attributes_reply_t *at = xcb_get_window_attributes_reply(X, xcb_get_window_attributes(X, id), NULL);
    xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X, xcb_get_geometry(X, id), NULL);
    if (!at || !g || at->_class == XCB_WINDOW_CLASS_INPUT_ONLY) {
        free(at);
        free(g);
        xcb_map_window(X, id);
        return;
    }
    if (at->override_redirect) {
        free(at);
        free(g);
        return;
    }
    int type = window_type(id);
    if (type == 2) {               /* dock, bildirim, ipucu: kendi yerinde, en üstte */
        xcb_map_window(X, id);
        overlay_add(id, g);
        free(at);
        free(g);
        return;
    }
    Cli *c = cli_find(id);
    if (!c)
        c = cli_new(id);
    if (!c) {
        free(at);
        free(g);
        return;
    }
    c->overlay = 0;
    c->depth = g->depth;
    read_class(c);
    read_protocols(c);
    xcb_icccm_get_wm_transient_for_reply(X, xcb_icccm_get_wm_transient_for(X, id), &c->transient, NULL);
    int nochrome = motif_no_decor(id) || type == 3;

    /* boyut ve konum */
    Rect wa = wm_work_area();
    int th = nochrome ? 0 : TITLE_H;
    int cw = mini(g->width, wa.w), ch = mini(g->height, wa.h - th);
    xcb_size_hints_t sh;
    int has_pos = 0, minw = 80, minh = 40;
    if (xcb_icccm_get_wm_normal_hints_reply(X, xcb_icccm_get_wm_normal_hints(X, id), &sh, NULL)) {
        has_pos = (sh.flags & (XCB_ICCCM_SIZE_HINT_US_POSITION | XCB_ICCCM_SIZE_HINT_P_POSITION)) && (g->x || g->y);
        if (sh.flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE) {
            minw = maxi(sh.min_width, 40);
            minh = maxi(sh.min_height, 20);
        }
    }
    int x, y;
    Cli *parent = c->transient ? cli_find(c->transient) : NULL;
    if (parent && parent->win) {
        Rect pr = parent->win->r;
        x = pr.x + (pr.w - cw) / 2;
        y = pr.y + (pr.h - ch - th) / 2;
    } else if (has_pos) {
        x = g->x;
        y = g->y - th;
    } else {
        Win **ws;
        int off = (wm_list(&ws) % 6) * 30;
        x = wa.x + (wa.w - cw) / 2 - 60 + off;
        y = wa.y + (wa.h - ch - th) / 2 - 30 + off;
    }
    /* GTK istemci tarafı gölge payı: görünen çerçeve üst çubuğun altında kalsın */
    int ext_top = 0;
    {
        xcb_get_property_reply_t *fr = xcb_get_property_reply(X,
            xcb_get_property(X, 0, id, A[A_GTK_FRAME_EXTENTS], XCB_ATOM_CARDINAL, 0, 4), NULL);
        if (fr && xcb_get_property_value_length(fr) >= 16)
            ext_top = (int)((uint32_t *)xcb_get_property_value(fr))[2];
        free(fr);
        if (ext_top > 100)
            ext_top = 0;
    }
    x = clampi(x, wa.x - cw + 80, wa.x + wa.w - 80);
    y = clampi(y, wa.y - ext_top, wa.y + wa.h - 40);
    if (type == 3) {
        x = (SCREEN_W - cw) / 2;
        y = (SCREEN_H - ch) / 2;
    }
    Win *w = wm_new_at(&APP_XWIN, (Rect){ x, y, cw, ch + th }, nochrome);
    if (!w) {
        free(at);
        free(g);
        return;
    }
    c->win = w;
    w->plat = c;
    w->alpha = nochrome && c->depth == 32;
    w->min_w = minw;
    w->min_h = minh;
    w->entry = entry_for(c);
    snprintf(w->app_name, sizeof w->app_name, "%s",
             w->entry ? w->entry->name : (c->wmclass[0] ? c->wmclass : "Uygulama"));
    read_title(c);
    if (!strcmp(w->title, APP_XWIN.name))
        wm_set_title(w, w->app_name);
    if (!nochrome) {
        c->tin = make_input(x, y, cw, th, cur_arrow);
        c->grip = make_input(x + cw - 18, y + ch + th - 18, 18, 18, cur_corner);
    }
    /* tıklayınca odakla: ilk tıklama uygulamaya da gider (ReplayPointer) */
    xcb_grab_button(X, 0, id, XCB_EVENT_MASK_BUTTON_PRESS, XCB_GRAB_MODE_SYNC, XCB_GRAB_MODE_ASYNC,
                    XCB_NONE, XCB_NONE, XCB_BUTTON_INDEX_ANY, XCB_MOD_MASK_ANY);
    uint32_t bw = 0;
    xcb_configure_window(X, id, XCB_CONFIG_WINDOW_BORDER_WIDTH, &bw);
    Rect cr = wm_content_rect(w);
    uint32_t v[4] = { (uint32_t)cr.x, (uint32_t)cr.y, (uint32_t)cr.w, (uint32_t)cr.h };
    xcb_configure_window(X, id, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
                         XCB_CONFIG_WINDOW_HEIGHT, v);
    c->x = cr.x; c->y = cr.y; c->w = cr.w; c->h = cr.h;
    uint32_t ext[4] = { 0, 0, (uint32_t)th, 0 };
    set_cardinals(id, A[A_NET_FRAME_EXTENTS], ext, 4);
    uint32_t wmstate[2] = { XCB_ICCCM_WM_STATE_NORMAL, XCB_NONE };
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, id, A[A_WM_STATE], A[A_WM_STATE], 32, 2, wmstate);
    uint32_t desk = 0;
    set_cardinals(id, A[A_NET_WM_DESKTOP], &desk, 1);
    xcb_atom_t st[8];
    int nst = get_atoms(id, A[A_NET_WM_STATE], st, 8);
    xcb_map_window(X, id);
    if (at->map_state == XCB_MAP_STATE_VIEWABLE) {   /* zaten açık (AxsDE yeniden başladı): MapNotify gelmez */
        c->mapped = 1;
        name_pixmap(c);
    }
    for (int i = 0; i < nst; i++)
        if (st[i] == A[A_NET_WM_STATE_FULLSCREEN])
            wm_set_fullscreen(w, 1);
    update_client_list();
    stack_dirty = 1;
    if (dbg)
        fprintf(stderr, "axsde: yönetiliyor 0x%x %s/%s %dx%d\n", id, c->wminst, c->wmclass, cw, ch);
    free(at);
    free(g);
}

static void unmanage(Cli *c)
{
    if (c->win) {
        Win *w = c->win;
        c->win = NULL;
        w->plat = NULL;
        wm_close(w);
    }
    cli_free(c);
    update_client_list();
}

/* ------------------------------------------------------------------ */
/* APP_XWIN: AxsDE'nin gözünden X penceresi                            */
/* ------------------------------------------------------------------ */

static void xw_draw(Win *w, Surf *s) { (void)w; (void)s; }   /* içerik X'ten doğrudan gelir */
static void xw_resize(Win *w)
{
    Cli *c = w->plat;
    if (c)
        c->need_full = 1;
    stack_dirty = 1;
}
static int xw_request_close(Win *w)
{
    Cli *c = w->plat;
    if (!c)
        return 0;
    if (c->can_delete)
        send_proto(c, A[A_WM_DELETE_WINDOW]);
    else
        xcb_kill_client(X, c->id);
    xcb_flush(X);
    return 1;
}

const App APP_XWIN = {
    .id = "x11", .name = "Uygulama", .desc = "", .icon = IC_EXEC, .w = 640, .h = 480,
    .draw = xw_draw, .resize = xw_resize, .request_close = xw_request_close, .external = 1,
};

void plat_win_closed(Win *w)
{
    if (w->app == &APP_XWIN) {
        Cli *c = w->plat;
        if (c)
            c->win = NULL;
        return;
    }
    IWin *iw = w->plat;
    if (iw) {
        xcb_destroy_window(X, iw->in);
        free(iw);
        w->plat = NULL;
        stack_dirty = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Ekran çıktısı (fb_*)                                                */
/* ------------------------------------------------------------------ */

static void *shm_make(xcb_shm_seg_t *seg, size_t size)
{
    int id = shmget(IPC_PRIVATE, size, IPC_CREAT | 0600);
    if (id < 0)
        return NULL;
    void *p = shmat(id, NULL, 0);
    shmctl(id, IPC_RMID, NULL);
    if (p == (void *)-1)
        return NULL;
    *seg = xcb_generate_id(X);
    xcb_shm_attach(X, *seg, (uint32_t)id, 0);
    return p;
}

static void grab_keys(void)
{
    /* X tuş kodu = evdev kodu + 8 (Linux'ta evdev sürücüsüyle) */
    struct { int code; uint16_t mod; } g[] = {
        { KEY_LEFTMETA, 0 }, { KEY_RIGHTMETA, 0 },
        { KEY_TAB, XCB_MOD_MASK_1 }, { KEY_F4, XCB_MOD_MASK_1 },
        { KEY_T, XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_1 },
    };
    uint16_t extra[] = { 0, XCB_MOD_MASK_LOCK, XCB_MOD_MASK_2, XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2 };
    for (size_t i = 0; i < sizeof g / sizeof g[0]; i++)
        for (size_t k = 0; k < 4; k++)
            xcb_grab_key(X, 1, root, g[i].mod | extra[k], (xcb_keycode_t)(g[i].code + 8),
                         XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
}

static void ewmh_init(void)
{
    xcb_atom_t sup[] = {
        A[A_NET_SUPPORTED], A[A_NET_SUPPORTING_WM_CHECK], A[A_NET_WM_NAME], A[A_NET_CLIENT_LIST],
        A[A_NET_CLIENT_LIST_STACKING], A[A_NET_ACTIVE_WINDOW], A[A_NET_WM_STATE], A[A_NET_WM_STATE_FULLSCREEN],
        A[A_NET_WM_STATE_MAXIMIZED_VERT], A[A_NET_WM_STATE_MAXIMIZED_HORZ], A[A_NET_WM_STATE_HIDDEN],
        A[A_NET_WM_STATE_FOCUSED], A[A_NET_CLOSE_WINDOW], A[A_NET_WM_MOVERESIZE], A[A_NET_WM_WINDOW_TYPE],
        A[A_NET_FRAME_EXTENTS], A[A_NET_REQUEST_FRAME_EXTENTS], A[A_NET_WORKAREA], A[A_NET_NUMBER_OF_DESKTOPS],
        A[A_NET_CURRENT_DESKTOP], A[A_NET_DESKTOP_GEOMETRY], A[A_NET_WM_DESKTOP], A[A_GTK_FRAME_EXTENTS],
    };
    set_atoms(root, A[A_NET_SUPPORTED], sup, (int)(sizeof sup / sizeof sup[0]));
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, root, A[A_NET_SUPPORTING_WM_CHECK], XCB_ATOM_WINDOW, 32, 1, &wcheck);
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, wcheck, A[A_NET_SUPPORTING_WM_CHECK], XCB_ATOM_WINDOW, 32, 1, &wcheck);
    xcb_change_property(X, XCB_PROP_MODE_REPLACE, wcheck, A[A_NET_WM_NAME], A[A_UTF8_STRING], 8, 5, "AxsDE");
    /* birleştirici biz: GTK saydam (ARGB) pencere, gölge ve yuvarlak köşe kullanır */
    if (!getenv("AXSDE_CM_YOK"))
        xcb_set_selection_owner(X, wcheck, A[A_NET_WM_CM_S0], XCB_CURRENT_TIME);
    uint32_t one = 1, zero = 0, geo[2] = { (uint32_t)SCREEN_W, (uint32_t)SCREEN_H };
    set_cardinals(root, A[A_NET_NUMBER_OF_DESKTOPS], &one, 1);
    set_cardinals(root, A[A_NET_CURRENT_DESKTOP], &zero, 1);
    set_cardinals(root, A[A_NET_DESKTOP_GEOMETRY], geo, 2);
}

static void scan_existing(void)
{
    xcb_query_tree_reply_t *t = xcb_query_tree_reply(X, xcb_query_tree(X, root), NULL);
    if (!t)
        return;
    xcb_window_t *ch = xcb_query_tree_children(t);
    int n = xcb_query_tree_children_length(t);
    for (int i = 0; i < n; i++) {
        if (is_ours(ch[i]))
            continue;
        xcb_get_window_attributes_reply_t *a = xcb_get_window_attributes_reply(X, xcb_get_window_attributes(X, ch[i]), NULL);
        if (!a)
            continue;
        if (a->map_state == XCB_MAP_STATE_VIEWABLE && a->_class == XCB_WINDOW_CLASS_INPUT_OUTPUT) {
            if (a->override_redirect) {
                xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X, xcb_get_geometry(X, ch[i]), NULL);
                if (g) {
                    overlay_add(ch[i], g);
                    free(g);
                }
            } else {
                manage(ch[i]);
            }
        }
        free(a);
    }
    free(t);
}

int fb_open(void)
{
    dbg = getenv("AXSDE_DEBUG") != NULL;
    /* kullanıcıya özel yollar: ayarlar ~/.config, uygulama soketi XDG_RUNTIME_DIR */
    const char *home = getenv("HOME") ? getenv("HOME") : "/tmp";
    char p[512];
    snprintf(p, sizeof p, "%s/.config", home);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/.config/axsde.conf", home);
    setenv("AXSDE_CONF", p, 0);
    snprintf(p, sizeof p, "%s/axsde.sock", getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp");
    setenv("AXSDE_SOCK", p, 0);
    int sn = 0;
    X = xcb_connect(NULL, &sn);
    if (xcb_connection_has_error(X)) {
        fprintf(stderr, "axsde: X sunucusuna bağlanılamadı (DISPLAY=%s)\n", getenv("DISPLAY") ? getenv("DISPLAY") : "");
        return -1;
    }
    xcb_screen_iterator_t it = xcb_setup_roots_iterator(xcb_get_setup(X));
    for (int i = 0; i < sn; i++)
        xcb_screen_next(&it);
    scr = it.data;
    root = scr->root;
    SCREEN_W = scr->width_in_pixels;
    SCREEN_H = scr->height_in_pixels;

    xcb_intern_atom_cookie_t ck[A_COUNT];
    for (int i = 0; i < A_COUNT; i++)
        ck[i] = xcb_intern_atom(X, 0, (uint16_t)strlen(ATOM_NAMES[i]), ATOM_NAMES[i]);
    for (int i = 0; i < A_COUNT; i++) {
        xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(X, ck[i], NULL);
        A[i] = r ? r->atom : XCB_NONE;
        free(r);
    }

    /* eklentiler */
    xcb_composite_query_version_reply_t *cv = xcb_composite_query_version_reply(X, xcb_composite_query_version(X, 0, 4), NULL);
    xcb_xfixes_query_version_reply_t *fv = xcb_xfixes_query_version_reply(X, xcb_xfixes_query_version(X, 5, 0), NULL);
    xcb_damage_query_version_reply_t *dv = xcb_damage_query_version_reply(X, xcb_damage_query_version(X, 1, 1), NULL);
    const xcb_query_extension_reply_t *de = xcb_get_extension_data(X, &xcb_damage_id);
    xcb_shm_query_version_reply_t *sv = xcb_shm_query_version_reply(X, xcb_shm_query_version(X), NULL);
    if (!cv || !fv || !dv || !de || !de->present || !sv || (cv->major_version == 0 && cv->minor_version < 3)) {
        fprintf(stderr, "axsde: X sunucusunda Composite/Damage/XFixes/MIT-SHM eksik\n");
        return -1;
    }
    damage_ev = de->first_event;
    free(cv); free(fv); free(dv); free(sv);

    /* pencere yöneticisi olmayı dene */
    uint32_t rmask = XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY |
                     XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_generic_error_t *err = xcb_request_check(X, xcb_change_window_attributes_checked(X, root, XCB_CW_EVENT_MASK, &rmask));
    if (err) {
        fprintf(stderr, "axsde: başka bir pencere yöneticisi çalışıyor\n");
        free(err);
        return -1;
    }
    xcb_composite_redirect_subwindows(X, root, XCB_COMPOSITE_REDIRECT_MANUAL);
    xcb_composite_get_overlay_window_reply_t *ow = xcb_composite_get_overlay_window_reply(X,
        xcb_composite_get_overlay_window(X, root), NULL);
    if (!ow)
        return -1;
    cow = ow->overlay_win;
    free(ow);
    xcb_xfixes_region_t empty = xcb_generate_id(X);
    xcb_xfixes_create_region(X, empty, 0, NULL);
    xcb_xfixes_set_window_shape_region(X, cow, XCB_SHAPE_SK_INPUT, 0, 0, empty);
    xcb_xfixes_destroy_region(X, empty);
    gc = xcb_generate_id(X);
    xcb_create_gc(X, gc, cow, 0, NULL);

    size_t sz = (size_t)SCREEN_W * SCREEN_H * 4;
    omem = shm_make(&oseg, sz);
    isize = sz;
    imem = shm_make(&iseg, isize);
    if (!omem || !imem) {
        fprintf(stderr, "axsde: paylaşımlı bellek ayrılamadı\n");
        return -1;
    }

    if (xcb_cursor_context_new(X, scr, &curctx) >= 0) {
        cur_arrow = xcb_cursor_load_cursor(curctx, "left_ptr");
        cur_corner = xcb_cursor_load_cursor(curctx, "bottom_right_corner");
        xcb_change_window_attributes(X, root, XCB_CW_CURSOR, &cur_arrow);
    }

    /* kendi pencerelerimiz */
    wcheck = make_input(-100, -100, 1, 1, XCB_NONE);
    xcb_map_window(X, wcheck);
    in_desk = make_input(0, 0, SCREEN_W, SCREEN_H, cur_arrow);
    xcb_map_window(X, in_desk);
    in_bar = make_input(0, 0, SCREEN_W, 34, cur_arrow);
    in_dock = make_input(0, 0, 10, 10, cur_arrow);
    in_modal = make_input(0, 0, SCREEN_W, SCREEN_H, cur_arrow);
    for (int i = 0; i < 4; i++)
        in_notif[i] = make_input(0, 0, 10, 10, cur_arrow);
    ewmh_init();
    grab_keys();
    xcb_flush(X);
    return 0;
}

void fb_close(void)
{
    if (X) {
        xcb_composite_release_overlay_window(X, root);
        xcb_flush(X);
        xcb_disconnect(X);
        X = NULL;
    }
}

void fb_present(Surf *back, Rect r)
{
    r = rect_isect(r, (Rect){ 0, 0, SCREEN_W, SCREEN_H });
    if (rect_empty(r) || !omem)
        return;
    for (int y = r.y; y < r.y + r.h; y++)
        memcpy(omem + (size_t)y * SCREEN_W + r.x, &back->px[y * back->stride + r.x], (size_t)r.w * 4);
    xcb_shm_put_image(X, cow, gc, (uint16_t)SCREEN_W, (uint16_t)SCREEN_H, (uint16_t)r.x, (uint16_t)r.y,
                      (uint16_t)r.w, (uint16_t)r.h, (int16_t)r.x, (int16_t)r.y, scr->root_depth,
                      XCB_IMAGE_FORMAT_Z_PIXMAP, 0, oseg, 0);
}

void fb_flush(void) { xcb_flush(X); }

/* ------------------------------------------------------------------ */
/* Girdi                                                               */
/* ------------------------------------------------------------------ */

int input_init(void) { return 0; }
void input_rescan(void) {}
int input_fds(int *fds, int max)
{
    if (max < 1)
        return 0;
    fds[0] = xcb_get_file_descriptor(X);
    return 1;
}

static int xmods(uint16_t st)
{
    int m = 0;
    if (st & XCB_MOD_MASK_SHIFT) m |= MOD_SHIFT;
    if (st & XCB_MOD_MASK_CONTROL) m |= MOD_CTRL;
    if (st & XCB_MOD_MASK_1) m |= MOD_ALT;
    if (st & XCB_MOD_MASK_4) m |= MOD_SUPER;
    if (st & XCB_MOD_MASK_5) m |= MOD_ALTGR;
    return m;
}

static void mouse_button(int press, int x, int y, int b, uint16_t st)
{
    input_set_mods(xmods(st));
    input_pointer(x, y);
    if (b == 4 || b == 5) {
        if (press) {
            MouseEv e = { M_WHEEL, x, y, 0, b == 4 ? 1 : -1, 0 };
            wm_on_mouse(&e);
        }
        return;
    }
    if (b > 3)
        return;
    MouseEv e = { press ? M_DOWN : M_UP, x, y, b == 3 ? 2 : b == 2 ? 3 : 1, 0, 1 };
    wm_on_mouse(&e);
}

/* _NET_WM_MOVERESIZE: işaretçiyi kökte yakalayıp kendimiz taşırız */
static void mr_start(Cli *c, int x, int y, int dir)
{
    if (!c->win || c->win->fullscreen)
        return;
    if (dir == 11) {
        mr.on = 0;
        return;
    }
    if (c->win->maximized && dir == 8) {   /* büyütülmüş pencere sürüklenince eski boyutuna dönsün */
        Rect old = c->win->restore;
        wm_toggle_max(c->win);
        Rect r = c->win->r;
        r.x = clampi(x - old.w / 2, 0, SCREEN_W - old.w);
        r.y = maxi(y - 12, wm_work_area().y);
        wm_move_win(c->win, r);
    }
    mr.on = 1;
    mr.w = c->win;
    mr.dir = dir;
    mr.sx = x;
    mr.sy = y;
    mr.start = c->win->r;
    xcb_grab_pointer(X, 0, root, XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION,
                     XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE,
                     dir == 8 || dir == 10 ? cur_arrow : cur_corner, XCB_CURRENT_TIME);
}

static void mr_motion(int x, int y)
{
    Win *w = mr.w;
    Win **ws;
    int n = wm_list(&ws), ok = 0;
    for (int i = 0; i < n; i++)
        ok |= ws[i] == w;
    if (!ok) {
        mr.on = 0;
        return;
    }
    int dx = x - mr.sx, dy = y - mr.sy;
    Rect r = mr.start;
    if (mr.dir == 8 || mr.dir == 10) {
        r.x += dx;
        r.y = maxi(r.y + dy, wm_work_area().y - TH(w));
    } else {
        int d = mr.dir, mw = w->min_w, mh = w->min_h + TH(w);
        /* 0 sol-üst 1 üst 2 sağ-üst 3 sağ 4 sağ-alt 5 alt 6 sol-alt 7 sol */
        if (d == 0 || d == 6 || d == 7) { int nw = maxi(r.w - dx, mw); r.x += r.w - nw; r.w = nw; }
        if (d == 2 || d == 3 || d == 4) r.w = maxi(r.w + dx, mw);
        if (d == 0 || d == 1 || d == 2) { int nh = maxi(r.h - dy, mh); r.y += r.h - nh; r.h = nh; }
        if (d == 4 || d == 5 || d == 6) r.h = maxi(r.h + dy, mh);
    }
    wm_move_win(w, r);
    if (w->plat)
        ((Cli *)w->plat)->need_full = 1;
}

/* ------------------------------------------------------------------ */
/* Pano (CLIPBOARD): AxsDE'nin metin alanları, terminali, Stüdyo'su    */
/* ------------------------------------------------------------------ */

static char *clip_text;
const char *clip_get(void)
{
    xcb_get_selection_owner_reply_t *o = xcb_get_selection_owner_reply(X, xcb_get_selection_owner(X, A[A_CLIPBOARD]), NULL);
    int ours = o && o->owner == wcheck;
    free(o);
    if (ours)
        return clip_text ? clip_text : "";
    static char buf[65536];
    char *argv[] = { "timeout", "2", "xclip", "-o", "-selection", "clipboard", NULL };
    if (run_capture(argv, buf, sizeof buf) < 0)
        buf[0] = 0;
    return buf;
}
static void clip_put(const char *t)
{
    free(clip_text);
    clip_text = strdup(t ? t : "");
    xcb_set_selection_owner(X, wcheck, A[A_CLIPBOARD], XCB_CURRENT_TIME);
    xcb_set_selection_owner(X, wcheck, XCB_ATOM_PRIMARY, XCB_CURRENT_TIME);
    xcb_flush(X);
}
void clip_set(const char *t) { clip_put(t); }
void clip_init(void)
{
    ui_clip_get = clip_get;
    ui_clip_set = clip_put;
}
int clip_fd(void) { return -1; }
void clip_io(void) {}
void clip_tick(void) {}

static void selection_request(xcb_selection_request_event_t *e)
{
    xcb_selection_notify_event_t n = { 0 };
    n.response_type = XCB_SELECTION_NOTIFY;
    n.requestor = e->requestor;
    n.selection = e->selection;
    n.target = e->target;
    n.time = e->time;
    n.property = XCB_NONE;
    xcb_atom_t prop = e->property ? e->property : e->target;
    if (e->selection != A[A_CLIPBOARD] && e->selection != XCB_ATOM_PRIMARY) {
        xcb_send_event(X, 0, e->requestor, XCB_EVENT_MASK_NO_EVENT, (const char *)&n);
        return;
    }
    const char *t = clip_text ? clip_text : "";
    if (e->target == A[A_TARGETS]) {
        xcb_atom_t tg[] = { A[A_TARGETS], A[A_UTF8_STRING], A[A_STRING], A[A_TEXT] };
        xcb_change_property(X, XCB_PROP_MODE_REPLACE, e->requestor, prop, XCB_ATOM_ATOM, 32, 4, tg);
        n.property = prop;
    } else if (e->target == A[A_UTF8_STRING] || e->target == A[A_STRING] || e->target == A[A_TEXT]) {
        size_t len = strlen(t);
        if (len > 200000)
            len = 200000;
        xcb_change_property(X, XCB_PROP_MODE_REPLACE, e->requestor, prop, e->target == A[A_STRING] ? A[A_STRING] : A[A_UTF8_STRING],
                            8, (uint32_t)len, t);
        n.property = prop;
    }
    xcb_send_event(X, 0, e->requestor, XCB_EVENT_MASK_NO_EVENT, (const char *)&n);
}

/* ------------------------------------------------------------------ */
/* Olay işleme                                                         */
/* ------------------------------------------------------------------ */

static void on_configure_request(xcb_configure_request_event_t *e)
{
    Cli *c = cli_find(e->window);
    if (c && c->win) {
        Win *w = c->win;
        if (w->fullscreen || w->maximized) {
            c->x = -99999;   /* bir sonraki eşitlemede yeniden yerine koy (istemciye ConfigureNotify) */
            return;
        }
        Rect r = w->r;
        int th = TH(w);
        if (e->value_mask & XCB_CONFIG_WINDOW_WIDTH) r.w = e->width;
        if (e->value_mask & XCB_CONFIG_WINDOW_HEIGHT) r.h = e->height + th;
        if (e->value_mask & XCB_CONFIG_WINDOW_X) r.x = e->x;
        if (e->value_mask & XCB_CONFIG_WINDOW_Y) r.y = e->y - th;
        if (memcmp(&r, &w->r, sizeof r))
            wm_move_win(w, r);
        else
            c->x = -99999;
        return;
    }
    uint32_t v[7];
    int n = 0;
    uint16_t m = 0;
    if (e->value_mask & XCB_CONFIG_WINDOW_X) { v[n++] = (uint32_t)e->x; m |= XCB_CONFIG_WINDOW_X; }
    if (e->value_mask & XCB_CONFIG_WINDOW_Y) { v[n++] = (uint32_t)e->y; m |= XCB_CONFIG_WINDOW_Y; }
    if (e->value_mask & XCB_CONFIG_WINDOW_WIDTH) { v[n++] = e->width; m |= XCB_CONFIG_WINDOW_WIDTH; }
    if (e->value_mask & XCB_CONFIG_WINDOW_HEIGHT) { v[n++] = e->height; m |= XCB_CONFIG_WINDOW_HEIGHT; }
    if (e->value_mask & XCB_CONFIG_WINDOW_BORDER_WIDTH) { v[n++] = e->border_width; m |= XCB_CONFIG_WINDOW_BORDER_WIDTH; }
    if (m)
        xcb_configure_window(X, e->window, m, v);
}

static void on_client_message(xcb_client_message_event_t *e)
{
    Cli *c = cli_find(e->window);
    uint32_t *d = e->data.data32;
    if (e->type == A[A_NET_REQUEST_FRAME_EXTENTS]) {
        uint32_t ext[4] = { 0, 0, motif_no_decor(e->window) ? 0 : TITLE_H, 0 };
        set_cardinals(e->window, A[A_NET_FRAME_EXTENTS], ext, 4);
        return;
    }
    if (!c || !c->win)
        return;
    Win *w = c->win;
    if (e->type == A[A_NET_WM_STATE]) {
        for (int k = 1; k <= 2; k++) {
            int cur = -1;
            if (d[k] == A[A_NET_WM_STATE_FULLSCREEN]) cur = w->fullscreen;
            else if (d[k] == A[A_NET_WM_STATE_MAXIMIZED_VERT] || d[k] == A[A_NET_WM_STATE_MAXIMIZED_HORZ]) cur = w->maximized;
            else continue;
            int want = d[0] == 1 ? 1 : d[0] == 0 ? 0 : !cur;
            if (want == cur)
                continue;
            if (d[k] == A[A_NET_WM_STATE_FULLSCREEN])
                wm_set_fullscreen(w, want);
            else if (!w->fullscreen)
                wm_toggle_max(w);
            if (k == 1 && (d[2] == A[A_NET_WM_STATE_MAXIMIZED_VERT] || d[2] == A[A_NET_WM_STATE_MAXIMIZED_HORZ]) &&
                (d[1] == A[A_NET_WM_STATE_MAXIMIZED_VERT] || d[1] == A[A_NET_WM_STATE_MAXIMIZED_HORZ]))
                break;   /* dikey+yatay tek bir büyütme */
        }
        set_net_state(c);
    } else if (e->type == A[A_NET_ACTIVE_WINDOW]) {
        wm_focus(w);
    } else if (e->type == A[A_NET_CLOSE_WINDOW]) {
        xw_request_close(w);
    } else if (e->type == A[A_NET_WM_MOVERESIZE]) {
        mr_start(c, (int)d[0], (int)d[1], (int)d[2]);
    } else if (e->type == A[A_WM_CHANGE_STATE] && d[0] == XCB_ICCCM_WM_STATE_ICONIC) {
        wm_minimize(w);
    }
}

static void on_property(xcb_property_notify_event_t *e)
{
    Cli *c = cli_find(e->window);
    if (!c)
        return;
    if (e->atom == A[A_NET_WM_NAME] || e->atom == XCB_ATOM_WM_NAME)
        read_title(c);
    else if (e->atom == A[A_WM_PROTOCOLS] || e->atom == XCB_ATOM_WM_HINTS)
        read_protocols(c);
    else if (e->atom == A[A_MOTIF_WM_HINTS] && c->win && !c->win->fullscreen) {
        int nd = motif_no_decor(c->id);
        if (nd != c->win->nochrome) {
            Win *w = c->win;
            Rect cr = wm_content_rect(w);
            w->nochrome = nd;
            w->alpha = nd && c->depth == 32;
            wm_move_win(w, (Rect){ cr.x, cr.y - TH(w), cr.w, cr.h + TH(w) });
            if (nd) {
                if (c->tin) { xcb_destroy_window(X, c->tin); c->tin = 0; c->tin_m = 0; }
                if (c->grip) { xcb_destroy_window(X, c->grip); c->grip = 0; c->grip_m = 0; }
            } else if (!c->tin) {
                c->tin = make_input(0, 0, 1, 1, cur_arrow);
                c->grip = make_input(0, 0, 18, 18, cur_corner);
            }
            stack_dirty = 1;
        }
    }
}

static void handle(xcb_generic_event_t *ev)
{
    int type = ev->response_type & 0x7F;
    if (type == 0) {
        if (dbg) {
            xcb_generic_error_t *er = (xcb_generic_error_t *)ev;
            fprintf(stderr, "axsde: X hatası %d (istek %d.%d)\n", er->error_code, er->major_code, er->minor_code);
        }
        return;
    }
    if (type == damage_ev + XCB_DAMAGE_NOTIFY) {
        xcb_damage_notify_event_t *e = (xcb_damage_notify_event_t *)ev;
        Cli *c = cli_find(e->drawable);
        xcb_damage_subtract(X, e->damage, XCB_NONE, XCB_NONE);
        if (c) {
            Rect a = { e->area.x, e->area.y, e->area.width, e->area.height };
            c->pend = rect_empty(c->pend) ? a : rect_union(c->pend, a);
        }
        return;
    }
    switch (type) {
    case XCB_MAP_REQUEST:
        manage(((xcb_map_request_event_t *)ev)->window);
        break;
    case XCB_MAP_NOTIFY: {
        xcb_map_notify_event_t *e = (xcb_map_notify_event_t *)ev;
        if (is_ours(e->window))
            break;
        Cli *c = cli_find(e->window);
        if (e->override_redirect && (!c || !c->win)) {
            xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(X, xcb_get_geometry(X, e->window), NULL);
            if (g) {
                overlay_add(e->window, g);
                free(g);
            }
        } else if (c) {
            c->mapped = 1;
            name_pixmap(c);
        }
        break;
    }
    case XCB_UNMAP_NOTIFY: {
        xcb_unmap_notify_event_t *e = (xcb_unmap_notify_event_t *)ev;
        Cli *c = cli_find(e->window);
        if (!c)
            break;
        if (c->win) {
            uint32_t wmstate[2] = { XCB_ICCCM_WM_STATE_WITHDRAWN, XCB_NONE };
            xcb_change_property(X, XCB_PROP_MODE_REPLACE, c->id, A[A_WM_STATE], A[A_WM_STATE], 32, 2, wmstate);
            unmanage(c);
        } else {
            c->mapped = 0;
            wm_damage((Rect){ c->x, c->y, c->w, c->h });
            stack_dirty = 1;
        }
        break;
    }
    case XCB_DESTROY_NOTIFY: {
        Cli *c = cli_find(((xcb_destroy_notify_event_t *)ev)->window);
        if (c)
            unmanage(c);
        break;
    }
    case XCB_CONFIGURE_NOTIFY: {
        xcb_configure_notify_event_t *e = (xcb_configure_notify_event_t *)ev;
        if (e->window == root) {
            if (e->width != SCREEN_W || e->height != SCREEN_H) {
                /* ekran çözünürlüğü değişti: AxsDE kendini yeniden başlatır, pencereleri yeniden yönetir */
                fb_close();
                char self[512];
                ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
                if (n > 0) {
                    self[n] = 0;
                    execl(self, self, (char *)NULL);
                }
                exit(1);
            }
            break;
        }
        Cli *c = cli_find(e->window);
        if (!c)
            break;
        int resized = e->width != c->w || e->height != c->h;
        if (!c->win) {
            wm_damage((Rect){ c->x, c->y, c->w, c->h });
            c->x = e->x;
            c->y = e->y;
            if (resized) {
                surf_resize(&c->surf, maxi(e->width, 1), maxi(e->height, 1));
            }
            wm_damage((Rect){ c->x, c->y, e->width, e->height });
        }
        c->w = e->width;
        c->h = e->height;
        if (c->win) {
            c->x = e->x;
            c->y = e->y;
        }
        if (resized && c->mapped)
            name_pixmap(c);
        break;
    }
    case XCB_CONFIGURE_REQUEST:
        on_configure_request((xcb_configure_request_event_t *)ev);
        break;
    case XCB_PROPERTY_NOTIFY:
        on_property((xcb_property_notify_event_t *)ev);
        break;
    case XCB_CLIENT_MESSAGE:
        on_client_message((xcb_client_message_event_t *)ev);
        break;
    case XCB_SELECTION_REQUEST:
        selection_request((xcb_selection_request_event_t *)ev);
        break;
    case XCB_SELECTION_CLEAR:
        break;
    case XCB_BUTTON_PRESS: {
        xcb_button_press_event_t *e = (xcb_button_press_event_t *)ev;
        Cli *c = cli_find(e->event);
        if (c && c->win) {   /* istemciye tıklama: odakla, olayı uygulamaya geçir */
            if (c->win != wm_focused())
                wm_focus(c->win);
            xcb_allow_events(X, XCB_ALLOW_REPLAY_POINTER, e->time);
            break;
        }
        if (mr.on)
            break;
        mouse_button(1, e->root_x, e->root_y, e->detail, e->state);
        break;
    }
    case XCB_BUTTON_RELEASE: {
        xcb_button_release_event_t *e = (xcb_button_release_event_t *)ev;
        if (mr.on) {
            mr.on = 0;
            xcb_ungrab_pointer(X, XCB_CURRENT_TIME);
            break;
        }
        if (!cli_find(e->event))
            mouse_button(0, e->root_x, e->root_y, e->detail, e->state);
        break;
    }
    case XCB_MOTION_NOTIFY: {
        xcb_motion_notify_event_t *e = (xcb_motion_notify_event_t *)ev;
        if (mr.on) {
            mr_motion(e->root_x, e->root_y);
            break;
        }
        input_set_mods(xmods(e->state));
        input_pointer(e->root_x, e->root_y);
        break;
    }
    case XCB_LEAVE_NOTIFY: {
        xcb_leave_notify_event_t *e = (xcb_leave_notify_event_t *)ev;
        if (e->mode == XCB_NOTIFY_MODE_NORMAL && !(e->state & XCB_BUTTON_MASK_1))
            input_pointer(-1000, -1000);   /* üzerinde olunan öğe vurgusu kalksın */
        break;
    }
    case XCB_KEY_PRESS:
    case XCB_KEY_RELEASE: {
        xcb_key_press_event_t *e = (xcb_key_press_event_t *)ev;
        input_set_mods(xmods(e->state));
        input_key(e->detail - 8, type == XCB_KEY_PRESS);
        break;
    }
    case XCB_MAPPING_NOTIFY:
        break;
    }
}

void input_read(int fd)
{
    (void)fd;
    xcb_generic_event_t *ev;
    while ((ev = xcb_poll_for_event(X))) {
        handle(ev);
        free(ev);
    }
    if (xcb_connection_has_error(X))
        wm_quit(0);
    fetch_pending();
}

/* ------------------------------------------------------------------ */
/* Eşitleme: AxsDE'nin durumunu X'e yansıt                             */
/* ------------------------------------------------------------------ */

int plat_sync(void)
{
    if (!X)
        return 0;
    Win **ws;
    int n = wm_list(&ws);
    Win *f = wm_focused();
    int modal = wm_modal();
    int full = f && f->fullscreen && !f->minimized;
    xcb_window_t stack[600];
    int ns = 0;
    stack[ns++] = in_desk;

    for (int i = 0; i < n; i++) {
        Win *w = ws[i];
        if (w->app == &APP_XWIN) {
            Cli *c = w->plat;
            if (!c)
                continue;
            Rect cr = wm_content_rect(w);
            if (w->minimized)
                cr.x = cr.y = -32000;
            if (cr.x != c->x || cr.y != c->y || cr.w != c->w || cr.h != c->h) {
                uint32_t v[4] = { (uint32_t)cr.x, (uint32_t)cr.y, (uint32_t)maxi(cr.w, 1), (uint32_t)maxi(cr.h, 1) };
                xcb_configure_window(X, c->id, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
                                     XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, v);
                c->x = cr.x;
                c->y = cr.y;
                if (cr.w != c->w || cr.h != c->h)
                    c->need_full = 1;
                set_net_state(c);
            }
            stack[ns++] = c->id;
            if (c->tin) {
                int show = !w->minimized && !w->nochrome && !w->fullscreen;
                Rect tr = { w->r.x, w->r.y, w->r.w, TITLE_H };
                place(c->tin, tr, show, &c->tin_r, &c->tin_m);
                Rect gr = { w->r.x + w->r.w - 18, w->r.y + w->r.h - 18, 18, 18 };
                place(c->grip, gr, show && !w->maximized, &c->grip_r, &c->grip_m);
                stack[ns++] = c->tin;
                stack[ns++] = c->grip;
            }
        } else {
            IWin *iw = w->plat;
            if (!iw) {
                iw = calloc(1, sizeof *iw);
                iw->in = make_input(w->r.x, w->r.y, w->r.w, w->r.h, cur_arrow);
                w->plat = iw;
            }
            place(iw->in, w->r, !w->minimized, &iw->last, &iw->mapped);
            stack[ns++] = iw->in;
        }
    }
    place(in_dock, rect_inset(wm_dock_rect(), -4), !full && !modal, &dock_r, &dock_m);
    place(in_bar, wm_bar_rect(), !full && !modal, &bar_r, &bar_m);
    stack[ns++] = in_dock;
    stack[ns++] = in_bar;
    Rect nr[4];
    int nn = wm_notif_rects(nr, 4);
    for (int i = 0; i < 4; i++) {
        place(in_notif[i], i < nn ? nr[i] : (Rect){ 0, 0, 1, 1 }, i < nn && !modal, &notif_r[i], &notif_m[i]);
        stack[ns++] = in_notif[i];
    }
    place(in_modal, (Rect){ 0, 0, SCREEN_W, SCREEN_H }, modal, &modal_r, &modal_m);
    stack[ns++] = in_modal;

    if (stack_dirty || ns != nlast_stack || memcmp(stack, last_stack, sizeof(xcb_window_t) * (size_t)ns)) {
        uint32_t bottom = XCB_STACK_MODE_BELOW;   /* kardeşsiz BELOW = en alt */
        xcb_configure_window(X, stack[0], XCB_CONFIG_WINDOW_STACK_MODE, &bottom);
        for (int i = 1; i < ns; i++) {
            uint32_t v[2] = { stack[i - 1], XCB_STACK_MODE_ABOVE };
            xcb_configure_window(X, stack[i], XCB_CONFIG_WINDOW_SIBLING | XCB_CONFIG_WINDOW_STACK_MODE, v);
        }
        for (int i = 0; i < ncli; i++)   /* açılır menüler, ipuçları en üstte */
            if (clis[i]->overlay && clis[i]->mapped) {
                uint32_t top = XCB_STACK_MODE_ABOVE;
                xcb_configure_window(X, clis[i]->id, XCB_CONFIG_WINDOW_STACK_MODE, &top);
            }
        memcpy(last_stack, stack, sizeof(xcb_window_t) * (size_t)ns);
        nlast_stack = ns;
        stack_dirty = 0;
    }

    /* klavye odağı */
    xcb_window_t want = wcheck;
    Cli *fc = NULL;
    if (!modal && f && f->app == &APP_XWIN && f->plat) {
        fc = f->plat;
        if (!fc->no_input)
            want = fc->id;
    }
    if (want != last_focus) {
        xcb_set_input_focus(X, XCB_INPUT_FOCUS_POINTER_ROOT, want, XCB_CURRENT_TIME);
        if (fc && fc->take_focus)
            send_proto(fc, A[A_WM_TAKE_FOCUS]);
        xcb_window_t act = fc ? fc->id : XCB_NONE;
        xcb_change_property(X, XCB_PROP_MODE_REPLACE, root, A[A_NET_ACTIVE_WINDOW], XCB_ATOM_WINDOW, 32, 1, &act);
        for (int i = 0; i < ncli; i++)
            set_net_state(clis[i]);
        last_focus = want;
    }

    /* kilit ekranı: klavyeyi etkin olarak yakala (bir uygulama odağı geri alamasın);
       yakalanamazsa (başka bir uygulamanın açık menüsü) sonraki turda yeniden denenir */
    static int kgrab;
    int lock = login_active();
    if (lock && !kgrab) {
        xcb_grab_keyboard_reply_t *g = xcb_grab_keyboard_reply(X,
            xcb_grab_keyboard(X, 1, wcheck, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC), NULL);
        kgrab = g && g->status == XCB_GRAB_STATUS_SUCCESS;
        free(g);
    } else if (!lock && kgrab) {
        xcb_ungrab_keyboard(X, XCB_CURRENT_TIME);
        kgrab = 0;
    }

    /* çalışma alanı (büyütülen uygulamalar için) */
    static Rect last_wa;
    Rect wa = wm_work_area();
    if (memcmp(&wa, &last_wa, sizeof wa)) {
        uint32_t v[4] = { (uint32_t)wa.x, (uint32_t)wa.y, (uint32_t)wa.w, (uint32_t)wa.h };
        set_cardinals(root, A[A_NET_WORKAREA], v, 4);
        last_wa = wa;
    }
    int more = fetch_pending();
    xcb_flush(X);
    xcb_generic_event_t *ev;
    while ((ev = xcb_poll_for_queued_event(X))) {
        handle(ev);
        free(ev);
        more = 1;
    }
    return more;
}

/* Üst katman pencereleri (menüler, ipuçları, bildirimler): her şeyin üstünde */
static void blit_pm(Surf *dst, int dx, int dy, const Surf *src, int premul)
{
    Rect d = rect_isect((Rect){ dx, dy, src->w, src->h }, dst->clip);
    for (int y = d.y; y < d.y + d.h; y++) {
        const uint32_t *sp = &src->px[(y - dy) * src->stride + (d.x - dx)];
        uint32_t *dp = &dst->px[y * dst->stride + d.x];
        if (!premul) {
            memcpy(dp, sp, (size_t)d.w * 4);
            continue;
        }
        for (int x = 0; x < d.w; x++) {
            uint32_t p = sp[x], a = p >> 24;
            if (a == 255) { dp[x] = p; continue; }
            if (!a) continue;
            uint32_t q = dp[x], ia = 255 - a;
            uint32_t r = ((p >> 16) & 255) + (((q >> 16) & 255) * ia) / 255;
            uint32_t g = ((p >> 8) & 255) + (((q >> 8) & 255) * ia) / 255;
            uint32_t b = (p & 255) + ((q & 255) * ia) / 255;
            dp[x] = 0xFF000000u | (mini((int)r, 255) << 16) | (mini((int)g, 255) << 8) | mini((int)b, 255);
        }
    }
}

void plat_draw_overlays(Surf *s, Rect clip)
{
    for (int i = 0; i < ncli; i++) {
        Cli *c = clis[i];
        if (!c->overlay || !c->mapped || !c->surf.px)
            continue;
        Rect r = { c->x, c->y, c->surf.w, c->surf.h };
        if (rect_empty(rect_isect(r, clip)))
            continue;
        blit_pm(s, c->x, c->y, &c->surf, c->depth == 32);
    }
}

int plat_soft_cursor(void) { return 0; }

void plat_system_settings(void)
{
    static const char *cands[] = { "cinnamon-settings", "gnome-control-center", "mate-control-center",
                                   "xfce4-settings-manager", NULL };
    for (int i = 0; cands[i]; i++) {
        char p[256];
        snprintf(p, sizeof p, "/usr/bin/%s", cands[i]);
        if (access(p, X_OK) == 0) {
            char *argv[] = { p, NULL };
            spawn_detached(argv);
            return;
        }
    }
    wm_notify("Sistem ayarları", "Ayarlar uygulaması bulunamadı", IC_SETTINGS);
}

void plat_open_network(void)
{
    if (access("/usr/bin/cinnamon-settings", X_OK) == 0) {
        char *argv[] = { "cinnamon-settings", "network", NULL };
        spawn_detached(argv);
    } else if (access("/usr/bin/nm-connection-editor", X_OK) == 0) {
        char *argv[] = { "nm-connection-editor", NULL };
        spawn_detached(argv);
    } else {
        wm_notify("Ağ", "Ağ ayarları uygulaması bulunamadı", IC_NETWORK);
    }
}

/* Bildirim köprüsü (axsde-bildirim, org.freedesktop.Notifications): "başlık<TAB>metin" satırları */
static int notif_fd = -2;
static void notif_poll(void)
{
    if (notif_fd == -2) {
        const char *rt = getenv("XDG_RUNTIME_DIR");
        char p[512];
        snprintf(p, sizeof p, "%s/axsde-bildirim", rt ? rt : "/tmp");
        struct stat st;
        if (lstat(p, &st) == 0 && !S_ISFIFO(st.st_mode))
            unlink(p);
        mkfifo(p, 0600);
        notif_fd = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    }
    if (notif_fd < 0)
        return;
    static char buf[8192];
    static size_t len;
    ssize_t r;
    while ((r = read(notif_fd, buf + len, sizeof buf - 1 - len)) > 0) {
        len += (size_t)r;
        buf[len] = 0;
        char *nl;
        while ((nl = memchr(buf, '\n', len))) {
            *nl = 0;
            char *body = strchr(buf, '\t');
            if (body)
                *body++ = 0;
            if (buf[0] || (body && body[0]))
                wm_notify(buf[0] ? buf : "Bildirim", body ? body : "", IC_ABOUT);
            size_t used = (size_t)(nl - buf) + 1;
            memmove(buf, nl + 1, len - used);
            len -= used;
        }
        if (len >= sizeof buf - 1)
            len = 0;
    }
}

void plat_tick(void)
{
    notif_poll();
    /* saat: sistemin saat dilimi (yaz saati dahil) */
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    tz_offset_min = (int)(lt.tm_gmtoff / 60);
    /* klavye düzeni AxsDE'de değiştiyse X'e de uygula (uygulamalar aynı düzeni kullansın) */
    static int last = -1;
    if (last != kb_layout) {
        if (last >= 0) {
            char *argv[] = { "setxkbmap", kb_layout == 0 ? "tr" : "us", NULL };
            char out[64];
            run_capture(argv, out, sizeof out);
        }
        last = kb_layout;
    }
}

int plat_power(int what)
{
    /* 0 kapat, 1 yeniden başlat, 2 oturumu kapat */
    if (what == 2) {
        wm_quit(0);
        return 1;
    }
    pid_t p = fork();
    if (p == 0) {
        setsid();
        execlp("systemctl", "systemctl", what == 1 ? "reboot" : "poweroff", (char *)NULL);
        execlp("loginctl", "loginctl", what == 1 ? "reboot" : "poweroff", (char *)NULL);
        _exit(127);
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Kilit ekranı parolası (PAM) ve SVG simgeler (librsvg)               */
/* ------------------------------------------------------------------ */

static void pam_no_delay(int st, unsigned us, void *d)
{
    (void)st; (void)us; (void)d;
}

static int pam_conv_cb(int n, const struct pam_message **msg, struct pam_response **resp, void *data)
{
    struct pam_response *r = calloc((size_t)n, sizeof *r);
    for (int i = 0; i < n; i++)
        if (msg[i]->msg_style == PAM_PROMPT_ECHO_OFF || msg[i]->msg_style == PAM_PROMPT_ECHO_ON)
            r[i].resp = strdup((const char *)data);
    *resp = r;
    return PAM_SUCCESS;
}

int plat_check_password(const char *pw)
{
    struct passwd *p = getpwuid(getuid());
    if (!p)
        return 0;
    struct pam_conv conv = { pam_conv_cb, (void *)pw };
    pam_handle_t *h = NULL;
    const char *svc = access("/etc/pam.d/axsde", F_OK) == 0 ? "axsde" : "login";
    if (pam_start(svc, p->pw_name, &conv, &h) != PAM_SUCCESS)
        return 0;
    /* pam_unix'in yanlış paroladaki ~2 sn bekleyişi ekranı dondurmasın (sarsıntı zaten uyarıyor) */
    pam_set_item(h, PAM_FAIL_DELAY, (const void *)pam_no_delay);
    int ok = pam_authenticate(h, 0) == PAM_SUCCESS;
    pam_end(h, PAM_SUCCESS);
    return ok;
}

int plat_svg_load(const char *path, int size, Surf *out)
{
    RsvgHandle *h = rsvg_handle_new_from_file(path, NULL);
    if (!h)
        return -1;
    cairo_surface_t *cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(cs);
    RsvgRectangle vp = { 0, 0, size, size };
    int ok = rsvg_handle_render_document(h, cr, &vp, NULL);
    cairo_destroy(cr);
    cairo_surface_flush(cs);
    if (ok) {
        *out = surf_new(size, size);
        const unsigned char *d = cairo_image_surface_get_data(cs);
        int st = cairo_image_surface_get_stride(cs);
        for (int y = 0; y < size; y++) {
            const uint32_t *row = (const uint32_t *)(d + (size_t)y * st);
            for (int x = 0; x < size; x++) {
                uint32_t p = row[x], a = p >> 24;
                if (a && a < 255) {   /* cairo önceden çarpılmış: düz alfaya çevir */
                    uint32_t r = ((p >> 16) & 255) * 255 / a, g = ((p >> 8) & 255) * 255 / a, b = (p & 255) * 255 / a;
                    p = (a << 24) | (mini((int)r, 255) << 16) | (mini((int)g, 255) << 8) | mini((int)b, 255);
                }
                out->px[y * out->stride + x] = p;
            }
        }
    }
    cairo_surface_destroy(cs);
    g_object_unref(h);
    return ok ? 0 : -1;
}

/* Başlangıçta açık pencereleri (AxsDE yeniden başlatıldıysa) yönet */
void plat_start(void)
{
    scan_existing();
    update_client_list();
    /* önceden açık pencereler (AxsDE yeniden başladı): yeni yönlendirilen içerikleri boş,
       uygulamalardan yeniden çizmelerini iste */
    for (int i = 0; i < ncli; i++) {
        xcb_clear_area(X, 1, clis[i]->id, 0, 0, 0, 0);
        clis[i]->need_full = 1;
    }
    xcb_flush(X);
}
#endif
