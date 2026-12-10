/* AxsDE - pencere yöneticisi, birleştirici, üst çubuk, dock, başlatıcı, menüler */
#define _GNU_SOURCE
#include "axsde.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <arpa/inet.h>
#include <math.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BAR_H      34
#define DOCK_ICON  50
#define DOCK_PAD   10
#define DOCK_H     (DOCK_ICON + 2 * DOCK_PAD + 4)
#define WIN_RAD    12
#define SHADOW     28
#define MAX_WINS   24
#define MAX_DMG    24


int wallpaper_idx;
int tz_offset_min = 180; /* Türkiye: UTC+3 */
const char *WALLPAPER_NAMES[N_WALLPAPERS] = { "Axs Gecesi", "Derin Okyanus", "Gün Batımı", "Kuzey Işıkları", "Sade Grafit" };

static Surf screen, wall, barbg;
static Win *wins[MAX_WINS]; /* z sırası: 0 en alt */
static int nwins, next_id = 1;
static Rect dmg[MAX_DMG];
static int ndmg;
static int mouse_x, mouse_y;
static int quit_code = -1;
static char clock_text[64];
static char net_text[64], bat_text[32];
static Rect net_rect;

/* sürükleme / boyutlandırma / yakalama */
static Win *drag_win, *resize_win, *grab_win;
static Rect resize_box; /* boyutlandırma önizlemesi (ekran koordinatı) */
static int drag_dx, drag_dy;
static int title_btn_win = -1, title_btn = -1; /* basılan başlık düğmesi */
static int hover_title_win = -1, hover_title_btn = -1;
static long last_click_ms;
static int last_click_x, last_click_y, last_click_btn;

/* dock */
static int dock_hover = -1;
static const App *DOCK_AXSOS[] = { &APP_TERMINAL, &APP_FILES, &APP_STUDIO, &APP_PACKAGES,
                                   &APP_MONITOR, &APP_SETTINGS, &APP_ABOUT };
/* Linux Mint: Market ve Hoş Geldin yerine sabitlenmiş .desktop uygulamaları (plat_dock_pins) */
static const App *DOCK_X11[] = { &APP_TERMINAL, &APP_FILES, &APP_STUDIO, &APP_MONITOR, &APP_SETTINGS };
#define DOCK (axsde_x11 ? DOCK_X11 : DOCK_AXSOS)
#define N_DOCK_MAX 7
#define N_DOCK (axsde_x11 ? 5 : 7)
typedef struct { const App *builtin; Win *win; AppEntry *entry; } DockItem;
static DockItem ditems[N_DOCK_MAX + 40];
static int ndock, nfixed;   /* nfixed: ayraçtan önceki sabit öğe sayısı */

/* Linux Mint: ~/.config/axsde-dock (satır başına .desktop kimliği) ya da varsayılan liste */
static int dock_pins(AppEntry **out, int max)
{
    static const char *DEF[] = { "firefox", "google-chrome", "mintinstall", "org.gnome.gedit",
                                 "xed", "libreoffice-writer", NULL };
    int n = 0;
    char path[512], buf[2048];
    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/.config/axsde-dock", home ? home : "/root");
    if (read_file(path, buf, sizeof buf) > 0) {
        for (char *line = strtok(buf, "\n"); line && n < max; line = strtok(NULL, "\n")) {
            char *e = line + strlen(line);
            while (e > line && (e[-1] == ' ' || e[-1] == '\r'))
                *--e = 0;
            if (*line && *line != '#') {
                AppEntry *a = apps_find(line);
                if (a)
                    out[n++] = a;
            }
        }
        return n;
    }
    for (int i = 0; DEF[i] && n < max && n < 4; i++) {
        AppEntry *a = apps_find(DEF[i]);
        if (!a || (!strcmp(DEF[i], "google-chrome") && apps_find("firefox")) ||
            (!strcmp(DEF[i], "xed") && apps_find("org.gnome.gedit")))
            continue;
        out[n++] = a;
    }
    return n;
}

static Win *entry_window(AppEntry *e)
{
    for (int i = nwins - 1; i >= 0; i--)
        if (wins[i]->entry == e && wins[i]->app->external)
            return wins[i];
    return NULL;
}

/* Dock öğeleri: sabit yerleşikler (+ Mint'te sabitlenmiş uygulamalar) + çalışan dış uygulamalar */
static void dock_build(void)
{
    ndock = 0;
    for (int i = 0; i < N_DOCK; i++)
        ditems[ndock++] = (DockItem){ DOCK[i], NULL, NULL };
    if (axsde_x11) {
        AppEntry *p[12];
        int np = dock_pins(p, 12);
        for (int i = 0; i < np; i++)
            ditems[ndock++] = (DockItem){ NULL, NULL, p[i] };
    }
    nfixed = ndock;
    for (int i = 0; i < nwins && ndock < N_DOCK_MAX + 36; i++) {
        Win *w = wins[i];
        if (!w->app->external)
            continue;
        int dup = 0;
        for (int k = N_DOCK; k < ndock; k++) {
            if (ditems[k].entry) {
                if (ditems[k].entry == w->entry)
                    dup = 1;
            } else if ((ditems[k].win->entry && w->entry && !strcmp(ditems[k].win->entry->id, w->entry->id)) ||
                       (!ditems[k].win->entry && !w->entry && !strcmp(win_app_name(ditems[k].win), win_app_name(w))))
                dup = 1;
        }
        if (!dup)
            ditems[ndock++] = (DockItem){ NULL, w, NULL };
    }
}

/* başlatıcı */
static int launcher_open;
static TextField lq;
static int lsel;
static Surf launcher_bg;
static int launcher_hover = -1;

/* menüler */
static MenuItem menu_items[MENU_MAX];
static int menu_n, menu_open, menu_hover = -1;
static Rect menu_rect;
static MenuCb menu_cb;   /* NULL: masaüstü kabuğunun kendi eylemleri (do_action) */
static int menu_ctx;

/* metin isteyen / onay kutusu */
static int prompt_open, prompt_field, prompt_ctx, prompt_hover = -1;
static int prompt_sel;   /* seçili bölümün sonu (baştan itibaren); yazınca yerine geçer */
static char prompt_title[96], prompt_msg[160], prompt_ok[32];
static TextField pf;
static PromptCb prompt_cb;
enum { ACT_NONE, ACT_SYSSET, ACT_POWEROFF, ACT_REBOOT, ACT_CONSOLE, ACT_TERMINAL, ACT_WALLPAPER,
       ACT_SETTINGS, ACT_ABOUT, ACT_FILES, ACT_STUDIO, ACT_LOCK };

/* bildirimler */
typedef struct { char title[64], body[320]; IconId icon; long until; } Notif;
static Notif notifs[4];
static int nnotif;

/* ------------------------------------------------------------------ */
/* Hasar (yeniden çizilecek bölgeler)                                  */
/* ------------------------------------------------------------------ */

void wm_damage(Rect r)
{
    r = rect_isect(r, (Rect){ 0, 0, SCREEN_W, SCREEN_H });
    if (rect_empty(r))
        return;
    for (int i = 0; i < ndmg; i++) {
        /* kesişen ya da çok yakın bölgeleri birleştir */
        Rect u = rect_union(dmg[i], r);
        long ua = (long)u.w * u.h, sa = (long)dmg[i].w * dmg[i].h + (long)r.w * r.h;
        if (ua <= sa + 8192) {
            dmg[i] = u;
            return;
        }
    }
    if (ndmg < MAX_DMG) {
        dmg[ndmg++] = r;
    } else {
        dmg[0] = rect_union(dmg[0], r);
    }
}

void wm_damage_all(void) { wm_damage((Rect){ 0, 0, SCREEN_W, SCREEN_H }); }

static Rect win_outer(Win *w)
{
    return (Rect){ w->r.x - SHADOW, w->r.y - SHADOW + 6, w->r.w + 2 * SHADOW, w->r.h + 2 * SHADOW + 6 };
}

Rect wm_content_rect(Win *w)
{
    return (Rect){ w->r.x, w->r.y + TH(w), w->r.w, w->r.h - TH(w) };
}

static Rect work_area(void)
{
    return (Rect){ 0, BAR_H, SCREEN_W, SCREEN_H - BAR_H - DOCK_H - 8 };
}

static int dock_x(int i)
{
    /* dış uygulamalardan önce ayraç için boşluk */
    return DOCK_PAD + 10 + i * (DOCK_ICON + 12) + (i >= nfixed ? 14 : 0);
}

static Rect dock_rect(void)
{
    dock_build();
    int w = dock_x(ndock) + DOCK_PAD - 2;
    return (Rect){ (SCREEN_W - w) / 2, SCREEN_H - DOCK_H - 8, w, DOCK_H };
}

/* ------------------------------------------------------------------ */
/* Duvar kâğıtları                                                     */
/* ------------------------------------------------------------------ */

/* wallpaper_render: duvar.c */

static void make_wallpaper(void)
{
    surf_resize(&wall, SCREEN_W, SCREEN_H);
    wallpaper_render(&wall, wallpaper_idx);

    /* üst çubuğun buzlu cam arka planı */
    surf_resize(&barbg, SCREEN_W, BAR_H);
    for (int y = 0; y < BAR_H; y++)
        memcpy(&barbg.px[y * SCREEN_W], &wall.px[y * SCREEN_W], (size_t)SCREEN_W * 4);
    blur_region(&barbg, (Rect){ 0, 0, SCREEN_W, BAR_H }, 12);
    surf_noclip(&barbg);
    fill_rect(&barbg, (Rect){ 0, 0, SCREEN_W, BAR_H }, ALPHA(HEX(0x0A0A12), 120));
    fill_rect(&barbg, (Rect){ 0, BAR_H - 1, SCREEN_W, 1 }, ALPHA(HEX(0xFFFFFF), 18));
}

void wm_wallpaper_changed(void)
{
    make_wallpaper();
    for (int i = 0; i < nwins; i++)
        wins[i]->dirty = 1;
    wm_damage_all();
}

/* ------------------------------------------------------------------ */
/* Pencereler                                                          */
/* ------------------------------------------------------------------ */

Win *wm_focused(void)
{
    for (int i = nwins - 1; i >= 0; i--)
        if (!wins[i]->minimized)
            return wins[i];
    return NULL;
}

Win *wm_find(const App *app)
{
    for (int i = nwins - 1; i >= 0; i--)
        if (wins[i]->app == app)
            return wins[i];
    return NULL;
}

static int win_index(Win *w)
{
    for (int i = 0; i < nwins; i++)
        if (wins[i] == w)
            return i;
    return -1;
}

static void damage_win(Win *w) { wm_damage(win_outer(w)); }

static void damage_bar(void) { wm_damage((Rect){ 0, 0, SCREEN_W, BAR_H }); }

/* Dock genişliği değişebilir: alt şeridin tamamını yenile */
static void damage_dock(void) { wm_damage((Rect){ 0, SCREEN_H - DOCK_H - 70, SCREEN_W, DOCK_H + 70 }); }

/* Dikdörtgenin yalnızca kenar şeritlerini hasarla (içini yeniden çizme) */
static void damage_outline(Rect r)
{
    if (rect_empty(r))
        return;
    int t = 4;
    wm_damage((Rect){ r.x - t, r.y - t, r.w + 2 * t, 2 * t });
    wm_damage((Rect){ r.x - t, r.y + r.h - t, r.w + 2 * t, 2 * t });
    wm_damage((Rect){ r.x - t, r.y - t, 2 * t, r.h + 2 * t });
    wm_damage((Rect){ r.x + r.w - t, r.y - t, 2 * t, r.h + 2 * t });
}

void wm_focus(Win *w)
{
    int i = win_index(w);
    if (i < 0)
        return;
    /* önceki odak: w dışındaki en üst görünür pencere */
    Win *old = NULL;
    for (int k = nwins - 1; k >= 0 && !old; k--)
        if (wins[k] != w && !wins[k]->minimized)
            old = wins[k];
    w->minimized = 0;
    for (int k = i; k + 1 < nwins; k++)
        wins[k] = wins[k + 1];
    wins[nwins - 1] = w;
    if (old && old != w) {
        old->dirty = 1;
        damage_win(old);
    }
    w->dirty = 1;
    damage_win(w);
    damage_bar();
    damage_dock();
    desktop_blur();
}

void wm_win_dirty(Win *w) { w->dirty = 1; }

void wm_set_title(Win *w, const char *title)
{
    snprintf(w->title, sizeof w->title, "%s", title);
    wm_damage((Rect){ w->r.x, w->r.y, w->r.w, maxi(TH(w), 1) });
    damage_bar();
}

static void win_resize(Win *w, int cw, int ch)
{
    cw = maxi(cw, w->min_w);
    ch = maxi(ch, w->min_h);
    Rect wa = work_area();
    cw = mini(cw, SCREEN_W);
    ch = mini(ch, wa.h + DOCK_H - TH(w));
    damage_win(w);
    w->r.w = cw;
    w->r.h = ch + TH(w);
    surf_resize(&w->content, cw, ch);
    if (w->app->resize)
        w->app->resize(w);
    w->dirty = 1;
    damage_win(w);
}

Win *wm_open(const App *app, const char *arg)
{
    return wm_open_sized(app, arg, app->w, app->h);
}

void wm_resize_content(Win *w, int cw, int ch)
{
    win_resize(w, cw, ch);
}

Win *wm_open_sized(const App *app, const char *arg, int req_w, int req_h)
{
    if (app->single) {
        Win *e = wm_find(app);
        if (e) {
            wm_focus(e);
            return e;
        }
    }
    if (nwins >= MAX_WINS) {
        wm_notify("Çok fazla pencere", "Yeni pencere açmadan önce birini kapatın.", IC_ABOUT);
        return NULL;
    }
    Win *w = calloc(1, sizeof *w);
    w->id = next_id++;
    w->app = app;
    snprintf(w->title, sizeof w->title, "%s", app->name);
    w->min_w = 320;
    w->min_h = 200;
    Rect wa = work_area();
    int cw = mini(req_w, wa.w - 40), ch = mini(req_h, wa.h - TITLE_H - 20);
    /* basamaklı yerleşim */
    int off = (nwins % 6) * 32;
    int x = (SCREEN_W - cw) / 2 - 80 + off;
    int y = wa.y + maxi(16, (wa.h - ch - TITLE_H) / 2 - 60) + off;
    w->r = (Rect){ clampi(x, 8, SCREEN_W - cw - 8), clampi(y, BAR_H + 8, SCREEN_H - 120), cw, ch + TITLE_H };
    w->content = surf_new(cw, ch);
    w->dirty = 1;
    wins[nwins++] = w;
    if (app->init)
        app->init(w, arg);
    wm_focus(w);
    return w;
}

void wm_close(Win *w)
{
    int i = win_index(w);
    if (i < 0)
        return;
    damage_win(w);
    if (w->app->close)
        w->app->close(w);
    plat_win_closed(w);
    if (drag_win == w) drag_win = NULL;
    if (resize_win == w) resize_win = NULL;
    if (grab_win == w) grab_win = NULL;
    surf_free(&w->content);
    surf_free(&w->chrome);
    memmove(&wins[i], &wins[i + 1], sizeof(Win *) * (nwins - i - 1));
    nwins--;
    free(w);
    Win *f = wm_focused();
    if (f) {
        f->dirty = 1;
        damage_win(f);
    }
    damage_bar();
    damage_dock();
}

static void toggle_max(Win *w)
{
    damage_win(w);
    if (w->maximized) {
        w->maximized = 0;
        w->r.x = w->restore.x;
        w->r.y = w->restore.y;
        win_resize(w, w->restore.w, w->restore.h - TH(w));
    } else {
        w->restore = w->r;
        w->maximized = 1;
        Rect wa = work_area(); /* üst çubuk ile dock arası */
        w->r.x = 0;
        w->r.y = wa.y;
        win_resize(w, SCREEN_W, wa.h - TH(w));
    }
    damage_win(w);
}

static void win_request_close(Win *w)
{
    if (w->app->request_close && w->app->request_close(w))
        return;
    wm_close(w);
}

static void minimize(Win *w)
{
    damage_win(w);
    w->minimized = 1;
    /* en alta taşı */
    int i = win_index(w);
    if (i > 0) {
        memmove(&wins[1], &wins[0], sizeof(Win *) * (size_t)i);
        wins[0] = w;
    }
    Win *f = wm_focused();
    if (f) {
        f->dirty = 1;
        damage_win(f);
    }
    damage_bar();
    damage_dock();
}

static Win *win_at(int x, int y)
{
    for (int i = nwins - 1; i >= 0; i--) {
        Win *w = wins[i];
        if (!w->minimized && rect_has(w->r, x, y))
            return w;
    }
    return NULL;
}

/* başlık düğmeleri: 0 kapat, 1 küçült, 2 büyüt */
static Rect title_btn_rect(Win *w, int i)
{
    return (Rect){ w->r.x + 14 + i * 22, w->r.y + (TH(w) - 14) / 2, 14, 14 };
}

/* ------------------------------------------------------------------ */
/* Bildirimler ve menüler                                              */
/* ------------------------------------------------------------------ */

static Rect notif_rect(int i) { return (Rect){ SCREEN_W - 380, BAR_H + 12 + i * 94, 364, 84 }; }

void wm_notify(const char *title, const char *body, IconId icon)
{
    if (nnotif == 4) {
        memmove(&notifs[0], &notifs[1], sizeof(Notif) * 3);
        nnotif--;
    }
    Notif *n = &notifs[nnotif++];
    snprintf(n->title, sizeof n->title, "%s", title);
    snprintf(n->body, sizeof n->body, "%s", body ? body : "");
    n->icon = icon;
    n->until = now_ms() + (strlen(n->body) > 50 ? 10000 : 4500); /* uzun (hata) iletileri daha uzun kalsın */
    for (int i = 0; i < 4; i++)
        wm_damage(notif_rect(i));
}

static void open_menu(int x, int y, const MenuItem *items, int n)
{
    if (n > MENU_MAX)
        n = MENU_MAX;
    menu_cb = NULL;
    menu_n = n;
    memcpy(menu_items, items, sizeof(MenuItem) * n);
    int w = 230;
    for (int i = 0; i < n; i++)
        w = maxi(w, text_width(F_UI, 14, items[i].label) + 70);
    int h = n * 36 + 12;
    menu_rect = (Rect){ clampi(x, 8, SCREEN_W - w - 8), clampi(y, BAR_H + 4, SCREEN_H - h - 8), w, h };
    menu_open = 1;
    menu_hover = -1;
    wm_damage(rect_inset(menu_rect, -30));
}

void wm_menu(int x, int y, const MenuItem *items, int n, MenuCb cb, int ctx)
{
    open_menu(x, y, items, n);
    menu_cb = cb;
    menu_ctx = ctx;
}

Win *wm_find_id(int id)
{
    for (int i = 0; i < nwins; i++)
        if (wins[i]->id == id)
            return wins[i];
    return NULL;
}

/* ---- metin isteyen kutu ---- */
static Rect prompt_rect(void)
{
    int w = 460, h = prompt_field ? 210 : 170;
    return (Rect){ (SCREEN_W - w) / 2, (SCREEN_H - h) / 2 - 60, w, h };
}
static Rect prompt_btn(int i) /* 0 iptal, 1 tamam */
{
    Rect r = prompt_rect();
    return (Rect){ r.x + r.w - 20 - (2 - i) * 132 + 12, r.y + r.h - 56, 120, 38 };
}
static Rect prompt_field_rect(void)
{
    Rect r = prompt_rect();
    return (Rect){ r.x + 22, r.y + 92, r.w - 44, 40 };
}

void wm_prompt(const char *title, const char *msg, const char *initial, const char *ok, int field,
               PromptCb cb, int ctx)
{
    snprintf(prompt_title, sizeof prompt_title, "%s", title);
    snprintf(prompt_msg, sizeof prompt_msg, "%s", msg ? msg : "");
    snprintf(prompt_ok, sizeof prompt_ok, "%s", ok ? ok : "Tamam");
    prompt_field = field;
    prompt_cb = cb;
    prompt_ctx = ctx;
    prompt_hover = -1;
    tf_set(&pf, initial ? initial : "");
    pf.focus = 1;
    /* imleç uzantının önünde: "Yeni belge|.txt" */
    const char *dot = strrchr(pf.buf, '.');
    if (dot && dot != pf.buf && pf.buf[0])
        pf.cur = (int)(dot - pf.buf);
    prompt_sel = pf.cur;
    prompt_open = 1;
    wm_damage(rect_inset(prompt_rect(), -40));
}

static void prompt_finish(int ok)
{
    if (!prompt_open)
        return;
    prompt_open = 0;
    wm_damage(rect_inset(prompt_rect(), -40));
    PromptCb cb = prompt_cb;
    prompt_cb = NULL;
    if (cb)
        cb(ok ? pf.buf : NULL, prompt_ctx);
}

static void draw_prompt(Surf *s)
{
    Rect r = prompt_rect();
    draw_shadow(s, r, 16, 30, 10, 170);
    fill_rrect(s, r, 16, ALPHA(HEX(0x1C1C2C), 250));
    stroke_rrect(s, r, 16, 1, ALPHA(HEX(0xFFFFFF), 34));
    draw_text(s, F_UI_BOLD, 17, r.x + 22, r.y + 22, T.text, prompt_title);
    draw_text_wrap(s, F_UI, 13, r.x + 22, r.y + 56, r.w - 44, 2, 17, T.subtext, prompt_msg);
    if (prompt_field == 2) {   /* parola: noktalar */
        TextField d = pf;
        int n = 0;
        for (const char *p = pf.buf; *p;) {
            utf8_next(&p);
            n++;
        }
        d.buf[0] = 0;
        for (int i = 0; i < n && i < 120; i++)
            strcat(d.buf, "•");
        d.len = (int)strlen(d.buf);
        d.cur = d.len;
        tf_draw(s, &d, prompt_field_rect(), "");
    } else if (prompt_field) {
        Rect fr = prompt_field_rect();
        tf_draw(s, &pf, fr, "");
        if (prompt_sel > 0) {
            int ty = fr.y + (fr.h - font_height(F_UI, 14)) / 2;
            fill_rrect(s, (Rect){ fr.x + 10, ty - 1, text_width_n(F_UI, 14, pf.buf, prompt_sel) + 4, font_height(F_UI, 14) + 2 },
                       4, ALPHA(T.accent, 110));
        }
    }
    for (int i = 0; i < 2; i++) {
        Rect b = prompt_btn(i);
        uint32_t bg = i ? T.accent : T.surface2;
        if (i == prompt_hover)
            bg = lighten(bg, 22);
        fill_rrect(s, b, 10, bg);
        draw_text_center(s, i ? F_UI_BOLD : F_UI, 14, b, HEX(0xFFFFFF), i ? prompt_ok : "İptal");
    }
}

static void prompt_mouse(MouseEv *e)
{
    if (e->kind == M_MOVE) {
        int h = -1;
        for (int i = 0; i < 2; i++)
            if (rect_has(prompt_btn(i), e->x, e->y))
                h = i;
        if (h != prompt_hover) {
            prompt_hover = h;
            wm_damage(prompt_rect());
        }
        return;
    }
    if (e->kind != M_DOWN)
        return;
    if (rect_has(prompt_btn(1), e->x, e->y))
        prompt_finish(1);
    else if (rect_has(prompt_btn(0), e->x, e->y) || !rect_has(prompt_rect(), e->x, e->y))
        prompt_finish(0);
}

static void close_menu(void)
{
    if (!menu_open)
        return;
    menu_open = 0;
    wm_damage(rect_inset(menu_rect, -30));
}

void spawn_detached(char *const argv[])
{
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            setsid();
            execvp(argv[0], argv);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
}

/* ---- kapanış ekranı ---- */
static int shutting;          /* 0 yok, 1 kapat, 2 yeniden başlat */
static long shut_at;
static int shut_spin;

void wm_shutdown(int reboot)
{
    if (shutting)
        return;
    shutting = reboot ? 2 : 1;
    shut_at = now_ms() + 900;   /* ekran görünsün, sonra kapat */
    close_menu();
    wm_damage_all();
}

static void draw_shutdown(Surf *s, Rect clip)
{
    fill_rect(s, clip, HEX(0x0B0B14));
    float cx = SCREEN_W / 2.0f, cy = SCREEN_H / 2.0f - 40;
    draw_logo(s, cx, cy, 120, T.accent, T.accent2);
    draw_text_center(s, F_UI, 20, (Rect){ 0, (int)cy + 96, SCREEN_W, 30 }, HEX(0xE5E5F0),
                     shutting == 2 ? "Yeniden başlatılıyor…" : "Kapatılıyor…");
    for (int i = 0; i < 8; i++) {   /* dönen noktalar */
        float a = (float)(i * 0.785398 + shut_spin * 0.4);
        int al = 60 + ((i + shut_spin) % 8) * 24;
        fill_circle(s, cx + cosf(a) * 16, cy + 160 + sinf(a) * 16, 3.2f, ALPHA(HEX(0xFFFFFF), mini(al, 255)));
    }
}

static void shutdown_tick(void)
{
    if (!shutting)
        return;
    shut_spin++;
    wm_damage((Rect){ SCREEN_W / 2 - 40, SCREEN_H / 2 + 80, 80, 80 });
    if (shut_at && now_ms() >= shut_at) {
        shut_at = 0;
        if (!plat_power(shutting == 2 ? 1 : 0)) {
            char *argv[] = { shutting == 2 ? "reboot" : "poweroff", NULL };
            spawn_detached(argv);
        }
    }
}

static void do_action(int a)
{
    switch (a) {
    case ACT_POWEROFF: wm_shutdown(0); break;
    case ACT_REBOOT: wm_shutdown(1); break;
    case ACT_CONSOLE: if (!plat_power(2)) wm_quit(0); break;
    case ACT_SYSSET: plat_system_settings(); break;
    case ACT_TERMINAL: wm_open(&APP_TERMINAL, NULL); break;
    case ACT_WALLPAPER:
        wallpaper_idx = (wallpaper_idx + 1) % N_WALLPAPERS;
        config_save();
        wm_wallpaper_changed();
        break;
    case ACT_SETTINGS: wm_open(&APP_SETTINGS, NULL); break;
    case ACT_ABOUT: wm_open(&APP_ABOUT, NULL); break;
    case ACT_LOCK: login_lock(); break;
    case ACT_FILES: wm_open(&APP_FILES, NULL); break;
    case ACT_STUDIO: wm_open(&APP_STUDIO, NULL); break;
    }
}

/* ------------------------------------------------------------------ */
/* Başlatıcı                                                           */
/* ------------------------------------------------------------------ */

static Rect launcher_rect(void)
{
    int w = 680, h = 560;
    return (Rect){ (SCREEN_W - w) / 2, maxi(BAR_H + 20, (SCREEN_H - h) / 2 - 40), w, h };
}

static int ci_contains(const char *hay, const char *needle) { return text_match(hay, needle); }

/* Arama: ad eşleşmeleri önce (baştan eşleşen en önde), sonra kimlik/açıklama/kategori */
static int launcher_matches(AppEntry **out)
{
    int n = 0;
    if (lq.buf[0] == '>')
        return 0;
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < n_apps && n < 64; i++) {
            AppEntry *a = &APPS[i];
            int prefix = text_prefix(a->name, lq.buf);
            int in_name = ci_contains(a->name, lq.buf);
            int other = ci_contains(a->desc, lq.buf) || ci_contains(a->id, lq.buf) || ci_contains(a->category, lq.buf);
            if ((pass == 0 && prefix) || (pass == 1 && in_name && !prefix) || (pass == 2 && other && !in_name))
                out[n++] = a;
        }
    return n;
}

static void render_scene(Rect clip, int with_overlays);

static void open_launcher(void)
{
    if (launcher_open)
        return;
    close_menu();
    launcher_open = 1;
    apps_scan(); /* marketten yeni kurulanlar görünsün */
    tf_set(&lq, "");
    lq.focus = 1;
    lsel = 0;
    /* arkadaki sahneyi bir kez çizip bulanıklaştır: yazarken tekrar gerekmez */
    Rect lr = launcher_rect();
    render_scene((Rect){ 0, 0, SCREEN_W, SCREEN_H }, 0);
    surf_resize(&launcher_bg, lr.w, lr.h);
    Rect full = { 0, 0, SCREEN_W, SCREEN_H };
    surf_noclip(&launcher_bg);
    blit(&launcher_bg, 0, 0, &screen, lr);
    (void)full;
    blur_region(&launcher_bg, (Rect){ 0, 0, lr.w, lr.h }, 14);
    wm_damage_all();
}

static void close_launcher(void)
{
    if (!launcher_open)
        return;
    launcher_open = 0;
    lq.focus = 0;
    wm_damage_all();
}

static void launcher_run(void)
{
    if (lq.buf[0] == '>') {
        const char *cmd = lq.buf + 1;
        while (*cmd == ' ')
            cmd++;
        if (*cmd)
            wm_run_in_terminal(cmd, cmd);
        close_launcher();
        return;
    }
    AppEntry *m[64];
    int n = launcher_matches(m);
    if (n) {
        AppEntry *a = m[clampi(lsel, 0, n - 1)];
        close_launcher();
        app_launch(a, NULL);
    }
}

#define L_COLS 5
static Rect launcher_tile(int i)
{
    Rect lr = launcher_rect();
    int tw = 122, th = 108;
    int gx = lr.x + (lr.w - L_COLS * tw) / 2;
    return (Rect){ gx + (i % L_COLS) * tw, lr.y + 88 + (i / L_COLS) * (th + 6), tw - 8, th };
}

static void draw_launcher(Surf *s)
{
    fill_rect(s, (Rect){ 0, 0, SCREEN_W, SCREEN_H }, ALPHA(HEX(0x05050A), 110));
    Rect lr = launcher_rect();
    draw_shadow(s, lr, 22, 40, 12, 150);
    /* buzlu cam */
    blit_rrect(s, lr.x, lr.y, &launcher_bg, (Rect){ 0, 0, lr.w, lr.h }, 22, 15);
    fill_rrect(s, lr, 22, ALPHA(HEX(0x16162A), 175));
    stroke_rrect(s, lr, 22, 1, ALPHA(HEX(0xFFFFFF), 40));

    Rect sf = { lr.x + 24, lr.y + 24, lr.w - 48, 46 };
    fill_rrect(s, sf, 14, ALPHA(HEX(0x000000), 90));
    stroke_rrect(s, sf, 14, 2, T.accent);
    draw_icon(s, IC_SEARCH, sf.x + 14, sf.y + 12, 22);
    int ty = sf.y + (sf.h - font_height(F_UI, 17)) / 2;
    if (!lq.len)
        draw_text(s, F_UI, 17, sf.x + 48, ty, T.muted, "Uygulama ara ya da > komut yaz…");
    else
        draw_text(s, F_UI, 17, sf.x + 48, ty, T.text, lq.buf);
    int cx = sf.x + 48 + text_width_n(F_UI, 17, lq.buf, lq.cur);
    fill_rect(s, (Rect){ cx, ty + 2, 2, font_height(F_UI, 17) - 4 }, T.accent2);

    if (lq.buf[0] == '>') {
        Rect hint = { lr.x + 40, lr.y + 110, lr.w - 80, 120 };
        fill_rrect(s, hint, 16, ALPHA(HEX(0xFFFFFF), 12));
        draw_icon(s, IC_TERMINAL, hint.x + 24, hint.y + 28, 64);
        draw_text(s, F_UI_BOLD, 17, hint.x + 110, hint.y + 34, T.text, "Terminalde çalıştır");
        draw_text_fit(s, F_MONO, 15, hint.x + 110, hint.y + 64, hint.w - 130, T.accent2, lq.buf + 1);
    } else {
        AppEntry *m[64];
        int n = launcher_matches(m);
        if (!n)
            draw_text_center(s, F_UI, 15, (Rect){ lr.x, lr.y + 160, lr.w, 40 }, T.subtext, "Eşleşen uygulama yok");
        for (int i = 0; i < n && i < L_COLS * 4; i++) {
            Rect t = launcher_tile(i);
            int sel = i == lsel, hov = i == launcher_hover;
            if (sel || hov)
                fill_rrect(s, t, 16, sel ? ALPHA(T.accent, 110) : ALPHA(HEX(0xFFFFFF), 22));
            app_draw_icon(s, m[i], t.x + (t.w - 56) / 2, t.y + 10, 56);
            draw_text_fit(s, F_UI_BOLD, 12, t.x + maxi(4, (t.w - text_width(F_UI_BOLD, 12, m[i]->name)) / 2), t.y + 72,
                          t.w - 8, T.text, m[i]->name);
            draw_text_center(s, F_UI, 11, (Rect){ t.x + 4, t.y + 90, t.w - 8, 14 }, T.subtext, m[i]->category);
        }
    }
    draw_text_center(s, F_UI, 12, (Rect){ lr.x, lr.y + lr.h - 36, lr.w, 20 }, T.muted,
                     "Enter: aç   ↑↓←→: seç   Esc: kapat   > komut: terminalde çalıştır");
}

/* ------------------------------------------------------------------ */
/* Çizim                                                               */
/* ------------------------------------------------------------------ */

static const char *GUN[] = { "Paz", "Pzt", "Sal", "Çar", "Per", "Cum", "Cmt" };
static const char *AY[] = { "Oca", "Şub", "Mar", "Nis", "May", "Haz", "Tem", "Ağu", "Eyl", "Eki", "Kas", "Ara" };

static void update_clock(void)
{
    time_t now = time(NULL) + tz_offset_min * 60;
    struct tm tm;
    gmtime_r(&now, &tm);
    char buf[64];
    snprintf(buf, sizeof buf, "%s %d %s  %02d:%02d", GUN[tm.tm_wday], tm.tm_mday, AY[tm.tm_mon], tm.tm_hour, tm.tm_min);
    if (strcmp(buf, clock_text)) {
        snprintf(clock_text, sizeof clock_text, "%s", buf);
        damage_bar();
    }
}

static void update_net(void)
{
    /* İlk etkin ağ arayüzünün IPv4 adresi (getifaddrs: netlink, alt süreç yok -> donma yok) */
    char buf[64] = "";
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) == 0) {
        for (struct ifaddrs *a = ifs; a && !buf[0]; a = a->ifa_next)
            if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET && !(a->ifa_flags & IFF_LOOPBACK) &&
                (a->ifa_flags & IFF_UP))
                inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, buf, sizeof buf);
        freeifaddrs(ifs);
    }
    if (strcmp(buf, net_text)) {
        snprintf(net_text, sizeof net_text, "%s", buf);
        damage_bar();
    }
    /* pil (dizüstü): /sys/class/power_supply/BAT* */
    char bt[32] = "";
    for (int i = 0; i < 3 && !bt[0]; i++) {
        char p[96], cap[16] = "", stt[32] = "";
        snprintf(p, sizeof p, "/sys/class/power_supply/BAT%d/capacity", i);
        if (read_file(p, cap, sizeof cap) <= 0)
            continue;
        snprintf(p, sizeof p, "/sys/class/power_supply/BAT%d/status", i);
        read_file(p, stt, sizeof stt);
        snprintf(bt, sizeof bt, "%s %%%d", !strncmp(stt, "Charging", 8) ? "Şarj" : "Pil", atoi(cap));
    }
    if (strcmp(bt, bat_text)) {
        snprintf(bat_text, sizeof bat_text, "%s", bt);
        damage_bar();
    }
}

static Rect bar_logo_rect(void) { return (Rect){ 8, 3, 118, BAR_H - 6 }; }
static Rect bar_power_rect(void) { return (Rect){ SCREEN_W - 44, 3, 36, BAR_H - 6 }; }
static Rect bar_layout_rect(void) { return (Rect){ SCREEN_W - 88, 5, 38, BAR_H - 10 }; }

static void draw_bar(Surf *s)
{
    blit(s, 0, 0, &barbg, (Rect){ 0, 0, SCREEN_W, BAR_H });
    Rect lg = bar_logo_rect();
    if (rect_has(lg, mouse_x, mouse_y) || launcher_open)
        fill_rrect(s, lg, 8, ALPHA(HEX(0xFFFFFF), 30));
    draw_logo(s, lg.x + 20, lg.y + lg.h / 2.0f, 20, T.accent2, T.accent);
    draw_text(s, F_UI_BOLD, 14, lg.x + 38, lg.y + (lg.h - font_height(F_UI_BOLD, 14)) / 2, T.text, "AxsOS");
    Win *f = wm_focused();
    if (f)
        draw_text(s, F_UI_BOLD, 13, lg.x + lg.w + 16, (BAR_H - font_height(F_UI_BOLD, 13)) / 2, T.subtext, win_app_name(f));

    draw_text_center(s, F_UI_BOLD, 13, (Rect){ 0, 0, SCREEN_W, BAR_H }, T.text, clock_text);

    Rect pw = bar_power_rect();
    if (rect_has(pw, mouse_x, mouse_y))
        fill_rrect(s, pw, 8, ALPHA(HEX(0xFFFFFF), 30));
    draw_icon(s, IC_POWER, pw.x + 8, pw.y + 4, 20);

    Rect kl = bar_layout_rect();
    fill_rrect(s, kl, 6, ALPHA(HEX(0xFFFFFF), rect_has(kl, mouse_x, mouse_y) ? 45 : 22));
    draw_text_center(s, F_UI_BOLD, 12, kl, T.text, kb_layout == 0 ? "TR" : "US");

    int nx = kl.x - 12;
    const char *nt = net_text[0] ? net_text : "Çevrimdışı";
    int nw = text_width(F_UI, 12, nt);
    nx -= nw;
    draw_text(s, F_UI, 12, nx, (BAR_H - font_height(F_UI, 12)) / 2, net_text[0] ? T.subtext : T.muted, nt);
    draw_icon(s, IC_NETWORK, nx - 22, 9, 16);
    net_rect = (Rect){ nx - 28, 4, kl.x - 6 - (nx - 28), BAR_H - 8 };
    if (bat_text[0]) {
        int bw = text_width(F_UI_BOLD, 12, bat_text);
        int bx = nx - 40 - bw;
        draw_text(s, F_UI_BOLD, 12, bx, (BAR_H - font_height(F_UI_BOLD, 12)) / 2,
                  atoi(strchr(bat_text, '%') + 1) <= 15 ? HEX(0xFF6B6B) : T.subtext, bat_text);
    }
}

static void draw_dock(Surf *s)
{
    Rect d = dock_rect();
    draw_shadow(s, d, 20, 24, 8, 120);
    fill_rrect(s, d, 22, ALPHA(HEX(0x14141F), 200));
    stroke_rrect(s, d, 22, 1, ALPHA(HEX(0xFFFFFF), 34));
    if (ndock > nfixed)
        fill_rect(s, (Rect){ d.x + dock_x(nfixed) - 13, d.y + 14, 1, d.h - 28 }, ALPHA(HEX(0xFFFFFF), 50));
    for (int i = 0; i < ndock; i++) {
        int x = d.x + dock_x(i);
        int y = d.y + DOCK_PAD;
        int sz = DOCK_ICON;
        if (i == dock_hover) {
            sz += 8;
            x -= 4;
            y -= 10;
        }
        if (ditems[i].builtin)
            draw_icon(s, ditems[i].builtin->icon, x, y, sz);
        else if (ditems[i].entry)
            app_draw_icon(s, ditems[i].entry, x, y, sz);
        else
            win_draw_icon(s, ditems[i].win, x, y, sz);
        if (ditems[i].builtin ? wm_find(ditems[i].builtin) != NULL :
            ditems[i].entry ? entry_window(ditems[i].entry) != NULL : 1)
            fill_circle(s, d.x + dock_x(i) + DOCK_ICON / 2.0f, d.y + d.h - 7, 2.5f, T.text);
    }
    if (dock_hover >= 0 && dock_hover < ndock) {
        const char *nm = ditems[dock_hover].builtin ? ditems[dock_hover].builtin->name :
                         ditems[dock_hover].entry ? ditems[dock_hover].entry->name : win_app_name(ditems[dock_hover].win);
        int tw = text_width(F_UI_BOLD, 13, nm) + 24;
        int cx = d.x + dock_x(dock_hover) + DOCK_ICON / 2;
        Rect tip = { cx - tw / 2, d.y - 44, tw, 30 };
        fill_rrect(s, tip, 9, ALPHA(HEX(0x101018), 235));
        stroke_rrect(s, tip, 9, 1, ALPHA(HEX(0xFFFFFF), 30));
        draw_text_center(s, F_UI_BOLD, 13, tip, T.text, nm);
    }
}

static Rect dock_tip_rect(void)
{
    Rect d = dock_rect();
    return (Rect){ d.x - 60, d.y - 50, d.w + 120, 50 };
}

static uint32_t str_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h;
}

/* Başlık çubuğunu (düğmeler, simge, başlık) pencereye ait yüzeye çiz. */
static void render_chrome(Win *w, int focused, int hov_idx)
{
    Surf *c = &w->chrome;
    surf_resize(c, w->r.w, TITLE_H);
    surf_noclip(c);
    int W = c->w;
    fill_rect(c, (Rect){ 0, 0, W, TITLE_H }, focused ? T.title_focus : T.title_blur);
    fill_rect(c, (Rect){ 0, TITLE_H - 1, W, 1 }, ALPHA(HEX(0x000000), 60));
    static const uint32_t BC[3] = { 0xFFF87171, 0xFFFBBF24, 0xFF34D399 };
    for (int i = 0; i < 3; i++) {
        float cx = 14 + i * 22 + 7.f, cy = (TITLE_H - 14) / 2 + 7.f;
        fill_circle(c, cx, cy, 6.5f, focused || hov_idx >= 0 ? BC[i] : T.overlay);
        if (hov_idx >= 0) {
            uint32_t k = ALPHA(HEX(0x000000), 150);
            if (i == 0) {
                draw_line(c, cx - 2.5f, cy - 2.5f, cx + 2.5f, cy + 2.5f, 1.4f, k);
                draw_line(c, cx - 2.5f, cy + 2.5f, cx + 2.5f, cy - 2.5f, 1.4f, k);
            } else {
                draw_line(c, cx - 3, cy, cx + 3, cy, 1.4f, k);
                if (i == 2)
                    draw_line(c, cx, cy - 3, cx, cy + 3, 1.4f, k);
            }
        }
    }
    int tw = mini(text_width(F_UI_BOLD, 13, w->title), W - 160);
    win_draw_icon(c, w, (W - tw) / 2 - 24, (TITLE_H - 18) / 2, 18);
    draw_text_fit(c, F_UI_BOLD, 13, (W - tw) / 2, (TITLE_H - font_height(F_UI_BOLD, 13)) / 2,
                  W - 160, focused ? T.text : T.muted, w->title);
}

static void blit_premul(Surf *dst, int dx, int dy, const Surf *src)
{
    Rect d = rect_isect((Rect){ dx, dy, src->w, src->h }, dst->clip);
    for (int y = d.y; y < d.y + d.h; y++) {
        const uint32_t *sp = &src->px[(y - dy) * src->stride + (d.x - dx)];
        uint32_t *dp = &dst->px[y * dst->stride + d.x];
        for (int x = 0; x < d.w; x++) {
            uint32_t p = sp[x], a = p >> 24;
            if (a == 255) { dp[x] = p; continue; }
            if (!a) continue;
            uint32_t q = dp[x], ia = 255 - a;
            uint32_t rb = ((q & 0xFF00FF) * ia >> 8) & 0xFF00FF, g = ((q & 0xFF00) * ia >> 8) & 0xFF00;
            uint32_t r2 = ((p & 0xFF00FF) + rb), g2 = ((p & 0xFF00) + g);
            if ((r2 >> 16) > 255) r2 = (r2 & 0xFFFF) | 0xFF0000;
            if ((r2 & 0x1FF) > 255) r2 = (r2 & 0xFF0000) | 0xFF;
            if (g2 > 0xFF00) g2 = 0xFF00;
            dp[x] = 0xFF000000u | (r2 & 0xFF00FF) | (g2 & 0xFF00);
        }
    }
}

static void draw_window(Surf *s, Win *w, int focused)
{
    Rect r = w->r;
    if (w->nochrome) {   /* kendi çerçevesini çizen pencere (GTK başlık çubuğu, tam ekran...) */
        if (w->alpha) {
            blit_premul(s, r.x, r.y, &w->content);
        } else {
            if (!w->fullscreen && !w->maximized)
                draw_shadow(s, r, 8, SHADOW, 6, focused ? 150 : 90);
            blit(s, r.x, r.y, &w->content, (Rect){ 0, 0, w->content.w, w->content.h });
        }
        return;
    }
    draw_shadow(s, r, WIN_RAD, SHADOW, 6, focused ? 150 : 90);
    int hov_idx = win_index(w) == hover_title_win ? hover_title_btn : -1;
    uint32_t key = str_hash(w->title) ^ ((uint32_t)r.w << 8) ^ (uint32_t)(focused ? 1 : 0) ^
                   ((uint32_t)(hov_idx + 2) << 4) ^ T.accent;
    if (!w->chrome.px || w->chrome.w != r.w || w->chrome_key != key) {
        render_chrome(w, focused, hov_idx);
        w->chrome_key = key;
    }
    blit_rrect(s, r.x, r.y, &w->chrome, (Rect){ 0, 0, r.w, TITLE_H }, WIN_RAD, 3);
    blit_rrect(s, r.x, r.y + TITLE_H, &w->content, (Rect){ 0, 0, w->content.w, w->content.h }, WIN_RAD, 12);
    stroke_rrect(s, r, WIN_RAD, 1, ALPHA(HEX(0xFFFFFF), focused ? 30 : 16));
}

static void draw_notifs(Surf *s)
{
    for (int i = 0; i < nnotif; i++) {
        Rect r = notif_rect(i);
        draw_shadow(s, r, 16, 20, 6, 110);
        fill_rrect(s, r, 16, ALPHA(HEX(0x1E1E2E), 240));
        stroke_rrect(s, r, 16, 1, ALPHA(HEX(0xFFFFFF), 30));
        draw_icon(s, notifs[i].icon, r.x + 14, r.y + 17, 40);
        draw_text_fit(s, F_UI_BOLD, 14, r.x + 68, r.y + 14, r.w - 84, T.text, notifs[i].title);
        draw_text_wrap(s, F_UI, 13, r.x + 68, r.y + 36, r.w - 84, 2, 17, T.subtext, notifs[i].body);
    }
}

static void draw_menu(Surf *s)
{
    Rect r = menu_rect;
    draw_shadow(s, r, 14, 24, 8, 140);
    fill_rrect(s, r, 14, ALPHA(HEX(0x1C1C2C), 245));
    stroke_rrect(s, r, 14, 1, ALPHA(HEX(0xFFFFFF), 34));
    for (int i = 0; i < menu_n; i++) {
        Rect it = { r.x + 6, r.y + 6 + i * 36, r.w - 12, 34 };
        if (i == menu_hover)
            fill_rrect(s, it, 9, T.accent);
        draw_icon(s, menu_items[i].icon, it.x + 10, it.y + 7, 20);
        draw_text(s, F_UI, 14, it.x + 42, it.y + (it.h - font_height(F_UI, 14)) / 2,
                  i == menu_hover ? HEX(0xFFFFFF) : T.text, menu_items[i].label);
    }
}

static void render_scene(Rect clip, int with_overlays)
{
    surf_clip(&screen, clip);
    if (shutting) {
        draw_shutdown(&screen, clip);
        return;
    }
    if (login_active()) {   /* giriş / kilit ekranı her şeyin yerine */
        login_draw(&screen, clip);
        return;
    }
    blit(&screen, clip.x, clip.y, &wall, clip);
    desktop_draw(&screen, clip);
    Win *f = wm_focused();
    for (int i = 0; i < nwins; i++) {
        Win *w = wins[i];
        if (w->minimized)
            continue;
        if (rect_empty(rect_isect(win_outer(w), clip)))
            continue;
        draw_window(&screen, w, w == f && !launcher_open);
    }
    int full = f && f->fullscreen && !f->minimized;
    if (!full && !rect_empty(rect_isect(clip, (Rect){ 0, 0, SCREEN_W, BAR_H })))
        draw_bar(&screen);
    if (!full && (!rect_empty(rect_isect(clip, rect_inset(dock_rect(), -40))) || !rect_empty(rect_isect(clip, dock_tip_rect()))))
        draw_dock(&screen);
    if (!with_overlays) {
        plat_draw_overlays(&screen, clip);
        return;
    }
    if (resize_win && !rect_empty(resize_box)) {
        stroke_rrect(&screen, resize_box, WIN_RAD, 3, T.accent2);
        stroke_rrect(&screen, rect_inset(resize_box, 3), WIN_RAD - 3, 1, ALPHA(HEX(0x000000), 120));
    }
    if (nnotif)
        draw_notifs(&screen);
    if (menu_open)
        draw_menu(&screen);
    if (launcher_open)
        draw_launcher(&screen);
    if (prompt_open)
        draw_prompt(&screen);
    plat_draw_overlays(&screen, clip);
}

static void compose(void)
{
    /* kirli pencere içeriklerini yeniden çiz */
    for (int i = 0; i < nwins; i++) {
        Win *w = wins[i];
        if (!w->dirty)
            continue;
        w->dirty = 0;
        w->dmg = (Rect){ 0, 0, 0, 0 };
        surf_noclip(&w->content);
        if (w->app->draw)
            w->app->draw(w, &w->content);
        if (w->minimized)
            continue;
        Rect cr = wm_content_rect(w);
        if (rect_empty(w->dmg))
            wm_damage(cr);
        else
            wm_damage((Rect){ cr.x + w->dmg.x, cr.y + w->dmg.y, w->dmg.w, w->dmg.h });
    }
    if (!ndmg)
        return;
    /* üst çubuğa değen hasar, tüm çubuğu kapsasın (cam efekti tutarlı kalsın) */
    for (int i = 0; i < ndmg; i++) {
        Rect d = dmg[i];
        int draw_cursor = plat_soft_cursor() && !rect_empty(rect_isect(d, (Rect){ mouse_x - 2, mouse_y - 2, 26, 30 }));
        render_scene(d, 1);
        if (draw_cursor)
            draw_arrow_cursor(&screen, mouse_x, mouse_y);
        fb_present(&screen, d);
    }
    fb_flush();
    ndmg = 0;
}

/* ------------------------------------------------------------------ */
/* Girdi                                                               */
/* ------------------------------------------------------------------ */

static void damage_cursor(int x, int y) { wm_damage((Rect){ x - 2, y - 2, 26, 30 }); }

static int dock_index_at(int x, int y)
{
    Rect d = dock_rect();
    if (!rect_has(d, x, y))
        return -1;
    for (int i = 0; i < ndock; i++) {
        Rect r = { d.x + dock_x(i) - 6, d.y, DOCK_ICON + 12, d.h };
        if (rect_has(r, x, y))
            return i;
    }
    return -1;
}

static void dock_click(int i)
{
    dock_build();
    if (i < 0 || i >= ndock)
        return;
    const App *a = ditems[i].builtin;
    Win *w = a ? wm_find(a) : ditems[i].entry ? entry_window(ditems[i].entry) : ditems[i].win;
    if (!w && ditems[i].entry) {
        app_launch(ditems[i].entry, NULL);
    } else if (!w) {
        wm_open(a, NULL);
    } else if (w == wm_focused()) {
        minimize(w);
    } else {
        wm_focus(w);
    }
}

static void to_content(Win *w, MouseEv *e, MouseEv *out)
{
    *out = *e;
    out->x = e->x - w->r.x;
    out->y = e->y - w->r.y - TH(w);
}

static void launcher_mouse(MouseEv *e)
{
    Rect lr = launcher_rect();
    if (e->kind == M_MOVE) {
        int h = -1;
        AppEntry *m[64];
        int n = launcher_matches(m);
        for (int i = 0; i < n && i < L_COLS * 4; i++)
            if (rect_has(launcher_tile(i), e->x, e->y))
                h = i;
        if (h != launcher_hover) {
            launcher_hover = h;
            wm_damage(lr);
        }
        return;
    }
    if (e->kind != M_DOWN)
        return;
    if (!rect_has(lr, e->x, e->y)) {
        close_launcher();
        return;
    }
    if (launcher_hover >= 0 && e->button == 2) {
        AppEntry *m[64];
        int n = launcher_matches(m);
        if (launcher_hover < n && desktop_add_shortcut(m[launcher_hover]->id) == 0)
            wm_notify("Masaüstüne eklendi", m[launcher_hover]->name, IC_HOME);
        return;
    }
    if (launcher_hover >= 0) {
        lsel = launcher_hover;
        launcher_run();
    }
}

void wm_on_mouse(MouseEv *e)
{
    if (e->kind == M_MOVE) {
        if (e->x == mouse_x && e->y == mouse_y)
            return;
        damage_cursor(mouse_x, mouse_y);
        int ox = mouse_x, oy = mouse_y;
        mouse_x = e->x;
        mouse_y = e->y;
        damage_cursor(mouse_x, mouse_y);
        /* üst çubuktaki hover efektleri */
        if (oy < BAR_H || mouse_y < BAR_H)
            if (rect_has(bar_logo_rect(), ox, oy) != rect_has(bar_logo_rect(), mouse_x, mouse_y) ||
                rect_has(bar_power_rect(), ox, oy) != rect_has(bar_power_rect(), mouse_x, mouse_y) ||
                rect_has(bar_layout_rect(), ox, oy) != rect_has(bar_layout_rect(), mouse_x, mouse_y))
                damage_bar();
    } else {
        mouse_x = e->x;
        mouse_y = e->y;
    }

    /* çift tıklama algılama */
    if (e->kind == M_DOWN) {
        long t = now_ms();
        if (t - last_click_ms < 420 && abs(e->x - last_click_x) < 5 && abs(e->y - last_click_y) < 5 && e->button == last_click_btn) {
            e->clicks = 2;
            last_click_ms = 0;
        } else {
            e->clicks = 1;
            last_click_ms = t;
        }
        last_click_x = e->x;
        last_click_y = e->y;
        last_click_btn = e->button;
    }

    if (shutting)
        return;
    if (login_active()) {
        login_mouse(e);
        return;
    }
    if (prompt_open) {
        prompt_mouse(e);
        return;
    }
    if (launcher_open) {
        launcher_mouse(e);
        return;
    }

    if (menu_open) {
        if (e->kind == M_MOVE) {
            int h = -1;
            for (int i = 0; i < menu_n; i++)
                if (rect_has((Rect){ menu_rect.x + 6, menu_rect.y + 6 + i * 36, menu_rect.w - 12, 34 }, e->x, e->y))
                    h = i;
            if (h != menu_hover) {
                menu_hover = h;
                wm_damage(menu_rect);
            }
            return;
        }
        if (e->kind == M_DOWN) {
            int act = (menu_hover >= 0 && rect_has(menu_rect, e->x, e->y)) ? menu_items[menu_hover].action : ACT_NONE;
            MenuCb cb = menu_cb;
            close_menu();
            if (cb) {
                if (act != ACT_NONE)
                    cb(act, menu_ctx);
            } else {
                do_action(act);
            }
        }
        return;
    }

    if (desktop_grabbing()) {    /* masaüstü simgesi sürükleniyor */
        desktop_mouse(e);
        return;
    }

    /* sürükleme / boyutlandırma */
    if (drag_win) {
        if (e->kind == M_MOVE) {
            damage_win(drag_win);
            drag_win->r.x = clampi(e->x - drag_dx, -drag_win->r.w + 80, SCREEN_W - 80);
            drag_win->r.y = clampi(e->y - drag_dy, BAR_H, SCREEN_H - 60);
            damage_win(drag_win);
        } else if (e->kind == M_UP) {
            drag_win = NULL;
        }
        return;
    }
    if (resize_win) {
        /* sürüklerken yalnızca çerçeve önizlemesi; gerçek boyut bırakınca uygulanır
           (her harekette pencere içeriğini yeniden oluşturmak yavaş makinede kasar) */
        Rect nb = resize_win->r;
        nb.w = clampi(e->x - nb.x, resize_win->min_w, SCREEN_W);
        nb.h = clampi(e->y - nb.y, resize_win->min_h + TH(resize_win), SCREEN_H - BAR_H);
        if (e->kind == M_MOVE) {
            damage_outline(resize_box);
            resize_box = nb;
            damage_outline(resize_box);
        } else if (e->kind == M_UP) {
            damage_outline(resize_box);
            win_resize(resize_win, nb.w, nb.h - TH(resize_win));
            resize_win = NULL;
            resize_box = (Rect){ 0, 0, 0, 0 };
        }
        return;
    }
    if (grab_win) {
        MouseEv ce;
        to_content(grab_win, e, &ce);
        if (grab_win->app->mouse)
            grab_win->app->mouse(grab_win, &ce);
        if (e->kind == M_UP)
            grab_win = NULL;
        return;
    }

    /* dock */
    int di = dock_index_at(e->x, e->y);
    Win *w = win_at(e->x, e->y);
    if (e->kind == M_MOVE) {
        int nh = (w && !rect_has(dock_rect(), e->x, e->y)) ? -1 : di;
        if (nh != dock_hover) {
            dock_hover = nh;
            wm_damage(dock_tip_rect());
            wm_damage(rect_inset(dock_rect(), -12));
        }
        /* başlık düğmesi hover */
        int hw = -1, hb = -1;
        if (w && e->y < w->r.y + TH(w))
            for (int i = 0; i < 3; i++)
                if (rect_has(rect_inset(title_btn_rect(w, i), -4), e->x, e->y)) {
                    hw = win_index(w);
                    hb = i;
                }
        if (hw != hover_title_win || hb != hover_title_btn) {
            if (hover_title_win >= 0 && hover_title_win < nwins)
                wm_damage((Rect){ wins[hover_title_win]->r.x, wins[hover_title_win]->r.y, 90, TH(wins[hover_title_win]) });
            hover_title_win = hw;
            hover_title_btn = hb;
            if (w)
                wm_damage((Rect){ w->r.x, w->r.y, 90, TH(w) });
        }
        if (w && e->y >= w->r.y + TH(w) && w->app->mouse) {
            MouseEv ce;
            to_content(w, e, &ce);
            w->app->mouse(w, &ce);
        }
        {   /* masaüstü simgesi vurgusu: pencere/dock üzerindeyken yok */
            MouseEv de = *e;
            if (w || di >= 0 || e->y < BAR_H)
                de.x = de.y = -10000;
            desktop_mouse(&de);
        }
        return;
    }

    if (e->kind == M_DOWN) {
        /* üst çubuk */
        if (e->y < BAR_H) {
            if (rect_has(bar_logo_rect(), e->x, e->y)) {
                open_launcher();
            } else if (rect_has(bar_power_rect(), e->x, e->y)) {
                static const MenuItem pm[] = {
                    { "Kapat", ACT_POWEROFF, IC_POWER },
                    { "Yeniden başlat", ACT_REBOOT, IC_REFRESH },
                    { "Metin konsoluna geç", ACT_CONSOLE, IC_TERMINAL },
                    { "AxsOS hakkında", ACT_ABOUT, IC_ABOUT },
                    { "Kilitle  (Super+L)", ACT_LOCK, IC_KEYBOARD },
                };
                static const MenuItem pm_x[] = {
                    { "Kapat", ACT_POWEROFF, IC_POWER },
                    { "Yeniden başlat", ACT_REBOOT, IC_REFRESH },
                    { "Oturumu kapat", ACT_CONSOLE, IC_HOME },
                    { "Kilitle  (Super+L)", ACT_LOCK, IC_KEYBOARD },
                    { "Sistem ayarları", ACT_SYSSET, IC_SETTINGS },
                };
                open_menu(SCREEN_W - 250, BAR_H + 4, axsde_x11 ? pm_x : pm, 5);
            } else if (axsde_x11 && rect_has(net_rect, e->x, e->y)) {
                plat_open_network();
            } else if (rect_has(bar_layout_rect(), e->x, e->y)) {
                kb_layout = !kb_layout;
                config_save();
                damage_bar();
                wm_notify("Klavye düzeni", LAYOUT_NAMES[kb_layout], IC_KEYBOARD);
            }
            return;
        }
        if (di >= 0 && e->button == 1) {
            dock_click(di);
            return;
        }
        /* bildirime tıklayınca kapat */
        for (int i = 0; i < nnotif; i++)
            if (rect_has(notif_rect(i), e->x, e->y)) {
                notifs[i].until = 0;
                return;
            }
        if (w) {
            desktop_blur();
            if (w != wm_focused())
                wm_focus(w);
            if (e->y < w->r.y + TH(w)) {
                for (int i = 0; i < 3; i++)
                    if (rect_has(rect_inset(title_btn_rect(w, i), -4), e->x, e->y)) {
                        title_btn_win = w->id;
                        title_btn = i;
                        return;
                    }
                if (e->clicks == 2) {
                    toggle_max(w);
                    return;
                }
                if (!w->maximized) {
                    drag_win = w;
                    drag_dx = e->x - w->r.x;
                    drag_dy = e->y - w->r.y;
                }
                return;
            }
            /* sağ-alt köşe: boyutlandır */
            if (!w->maximized && e->x >= w->r.x + w->r.w - 18 && e->y >= w->r.y + w->r.h - 18) {
                resize_win = w;
                resize_box = w->r;
                return;
            }
            grab_win = w;
            MouseEv ce;
            to_content(w, e, &ce);
            if (w->app->mouse)
                w->app->mouse(w, &ce);
            return;
        }
        /* masaüstü: simgeler, sağ tık menüsü */
        desktop_mouse(e);
        return;
    }

    if (e->kind == M_UP) {
        if (title_btn >= 0) {
            Win *tw = NULL;
            for (int i = 0; i < nwins; i++)
                if (wins[i]->id == title_btn_win)
                    tw = wins[i];
            int b = title_btn;
            title_btn = -1;
            if (tw && rect_has(rect_inset(title_btn_rect(tw, b), -4), e->x, e->y)) {
                if (b == 0) win_request_close(tw);
                else if (b == 1) minimize(tw);
                else toggle_max(tw);
            }
        }
        return;
    }

    if (e->kind == M_WHEEL && w && w->app->mouse && e->y >= w->r.y + TH(w)) {
        MouseEv ce;
        to_content(w, e, &ce);
        w->app->mouse(w, &ce);
    }
}

static void cycle_windows(void)
{
    if (nwins < 2)
        return;
    /* en alttaki pencereyi öne getir */
    wm_focus(wins[0]);
}

void wm_on_key(KeyEv *e)
{
    static int super_alone;
    if ((e->code == KEY_LEFTMETA || e->code == KEY_RIGHTMETA) && login_active())
        return;
    if (e->code == KEY_LEFTMETA || e->code == KEY_RIGHTMETA) {
        if (e->down == 1 && !(e->mods & ~MOD_SUPER))
            super_alone = 1;
        else if (!e->down && super_alone) {
            super_alone = 0;
            if (launcher_open)
                close_launcher();
            else
                open_launcher();
        }
        return;
    }
    if (e->down)
        super_alone = 0;
    if (login_active()) {
        login_key(e);
        return;
    }
    if (e->down && (e->mods & MOD_SUPER) && e->code == KEY_L) {
        close_launcher();
        close_menu();
        login_lock();
        return;
    }
    if (prompt_open) {
        if (!e->down)
            return;
        if (e->code == KEY_ESC) {
            prompt_finish(0);
            return;
        }
        if (prompt_field == 2 && (e->mods & MOD_CTRL) && (e->code == KEY_C || e->code == KEY_X))
            return;   /* parola panoya kopyalanmasın */
        if (prompt_field && (e->mods & MOD_CTRL) && e->code == KEY_A) {
            prompt_sel = pf.cur = pf.len;
            wm_damage(prompt_field_rect());
            return;
        }
        if (prompt_field && prompt_sel > 0) {
            int c = e->code;
            if (c == KEY_LEFT || c == KEY_RIGHT || c == KEY_HOME || c == KEY_END) {
                prompt_sel = 0;
            } else if (c != KEY_ENTER && c != KEY_KPENTER && (e->ch || c == KEY_BACKSPACE || c == KEY_DELETE)) {
                /* seçili bölümü sil; Backspace/Delete yalnızca siler */
                memmove(pf.buf, pf.buf + prompt_sel, pf.len - prompt_sel + 1);
                pf.len -= prompt_sel;
                pf.cur = 0;
                prompt_sel = 0;
                wm_damage(prompt_field_rect());
                if (c == KEY_BACKSPACE || c == KEY_DELETE)
                    return;
            }
        }
        int r = prompt_field ? tf_key(&pf, e) : (e->code == KEY_ENTER || e->code == KEY_KPENTER) ? 2 : 0;
        if (r == 2)
            prompt_finish(1);
        else if (r)
            wm_damage(prompt_field_rect());
        return;
    }
    if (!e->down) {
        Win *f = wm_focused();
        if (f && f->app->key && !launcher_open && !desktop_focused())
            f->app->key(f, e);
        return;
    }
    int m = e->mods & ~(MOD_SHIFT);
    /* genel kısayollar */
    if ((m == MOD_CTRL && e->code == KEY_SPACE) || (m == MOD_ALT && e->code == KEY_F1)) {
        if (launcher_open)
            close_launcher();
        else
            open_launcher();
        return;
    }
    if (m == (MOD_CTRL | MOD_ALT) && e->code == KEY_T) {
        close_launcher();
        wm_open(&APP_TERMINAL, NULL);
        return;
    }
    if (m == (MOD_CTRL | MOD_ALT) && e->code == KEY_BACKSPACE) {
        wm_quit(0);
        return;
    }
    if (m == MOD_ALT && e->code == KEY_TAB) {
        cycle_windows();
        return;
    }
    if (m == MOD_ALT && e->code == KEY_F4) {
        Win *f = wm_focused();
        if (f)
            win_request_close(f);
        return;
    }
    if (menu_open && e->code == KEY_ESC) {
        close_menu();
        return;
    }
    if (launcher_open) {
        AppEntry *mm[64];
        int n = launcher_matches(mm);
        switch (e->code) {
        case KEY_ESC: close_launcher(); return;
        case KEY_ENTER: case KEY_KPENTER: launcher_run(); return;
        case KEY_RIGHT: if (lq.cur == lq.len) { lsel = mini(lsel + 1, maxi(n - 1, 0)); wm_damage(launcher_rect()); return; } break;
        case KEY_LEFT: if (lq.cur == lq.len && lsel > 0) { lsel--; wm_damage(launcher_rect()); return; } break;
        case KEY_DOWN: lsel = mini(lsel + L_COLS, maxi(n - 1, 0)); wm_damage(launcher_rect()); return;
        case KEY_UP: lsel = maxi(lsel - L_COLS, 0); wm_damage(launcher_rect()); return;
        }
        if (tf_key(&lq, e)) {
            lsel = 0;
            wm_damage(launcher_rect());
        }
        return;
    }
    if (desktop_focused()) {
        desktop_key(e);
        return;
    }
    Win *f = wm_focused();
    if (f && f->app->key)
        f->app->key(f, e);
}

/* ------------------------------------------------------------------ */
/* Yardımcılar (uygulamalar için)                                      */
/* ------------------------------------------------------------------ */

void wm_run_in_terminal(const char *cmd, const char *title)
{
    Win *w = wm_open(&APP_TERMINAL, cmd);
    if (w && title)
        wm_set_title(w, title);
}

static int ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && !strcmp(s + a - b, suf);
}

void wm_open_file(const char *path)
{
    struct stat st;
    if (stat(path, &st) < 0)
        return;
    if (S_ISDIR(st.st_mode)) {
        wm_open(&APP_FILES, path);
        return;
    }
    AppEntry *ae = apps_for_file(path);
    if (ae) {
        app_launch(ae, path);
        return;
    }
    static const char *win_ext[] = { ".exe", ".msi", ".bat", ".lnk", ".com", ".EXE", ".MSI", NULL };
    for (int i = 0; win_ext[i]; i++)
        if (ends_with(path, win_ext[i])) {
            wm_notify("Windows programı", "Çalıştırmak için WTA gerekli: Uygulama Marketi'nden kur", IC_PACKAGES);
            wm_open(&APP_PACKAGES, "wta");
            return;
        }
    if (ends_with(path, ".desktop")) {   /* Windows programı kısayolu (WTA/Wine) */
        char buf[4096];
        if (read_file(path, buf, sizeof buf) > 0 && strstr(buf, "wine") && access("/usr/bin/wta", X_OK) == 0) {
            char *argv[] = { "/usr/bin/wta", "--menu", (char *)path, NULL };
            spawn_detached(argv);
            return;
        }
    }
    if (axsde_x11 && ends_with(path, ".desktop")) {   /* Mint: uygulama başlatıcısı */
        char *argv[] = { "gio", "launch", (char *)path, NULL };
        spawn_detached(argv);
        return;
    }
    if (axsde_x11 && !ends_with(path, ".axs") && !ends_with(path, ".nyl")) {
        /* Linux Mint: sistemin varsayılan uygulaması */
        char *argv[] = { "xdg-open", (char *)path, NULL };
        spawn_detached(argv);
        return;
    }
    static const char *img_ext[] = { ".png", ".jpg", ".jpeg", ".bmp", ".gif", NULL };
    for (int i = 0; img_ext[i]; i++)
        if (ends_with(path, img_ext[i])) {
            wm_notify("Resim Görüntüleyici gerekli", "Uygulama Marketi'nden kurabilirsin", IC_PACKAGES);
            return;
        }
    static const char *text_ext[] = { ".axs", ".nyl", ".txt", ".md", ".sh", ".c", ".h", ".py", ".conf",
                                      ".json", ".csv", ".html", ".js", ".css", ".list", NULL };
    for (int i = 0; text_ext[i]; i++)
        if (ends_with(path, text_ext[i])) {
            wm_open(&APP_STUDIO, path);
            return;
        }
    if (ends_with(path, ".axp")) {
        char cmd[1024];
        snprintf(cmd, sizeof cmd, "axpkg install '%s'", path);
        wm_run_in_terminal(cmd, "Paket kurulumu");
        return;
    }
    if (st.st_mode & 0111) {
        char cmd[1024];
        snprintf(cmd, sizeof cmd, "'%s'", path);
        wm_run_in_terminal(cmd, path);
        return;
    }
    if (st.st_size < 1024 * 1024)
        wm_open(&APP_STUDIO, path);
}

void wm_quit(int code) { quit_code = code; }

/* ------------------------------------------------------------------ */
/* Platform katmanına açılanlar (X11: istemci pencereleri)             */
/* ------------------------------------------------------------------ */

int wm_list(Win ***out) { *out = wins; return nwins; }
int wm_modal(void) { return menu_open || launcher_open || prompt_open || login_active() || shutting; }
Rect wm_bar_rect(void) { return (Rect){ 0, 0, SCREEN_W, BAR_H }; }
Rect wm_dock_rect(void) { return dock_rect(); }
Rect wm_work_area(void) { return work_area(); }
int wm_notif_rects(Rect *out, int max)
{
    int n = 0;
    for (int i = 0; i < nnotif && n < max; i++)
        out[n++] = notif_rect(i);
    return n;
}

/* Verilen çerçeveyle (ekran koordinatı, başlık dahil) pencere aç: kademeli yerleşim yok */
Win *wm_new_at(const App *app, Rect frame, int nochrome)
{
    if (nwins >= MAX_WINS)
        return NULL;
    Win *w = calloc(1, sizeof *w);
    w->id = next_id++;
    w->app = app;
    w->nochrome = nochrome;
    snprintf(w->title, sizeof w->title, "%s", app->name);
    w->min_w = 80;
    w->min_h = 40;
    w->r = frame;
    w->content = surf_new(maxi(frame.w, 1), maxi(frame.h - TH(w), 1));
    wins[nwins++] = w;
    wm_focus(w);
    return w;
}

void wm_begin_move(Win *w, int mx, int my)
{
    if (w->maximized || w->fullscreen)
        return;
    drag_win = w;
    drag_dx = mx - w->r.x;
    drag_dy = my - w->r.y;
    mouse_x = mx;
    mouse_y = my;
}

void wm_begin_resize(Win *w)
{
    if (w->maximized || w->fullscreen)
        return;
    resize_win = w;
    resize_box = w->r;
}

void wm_toggle_max(Win *w) { toggle_max(w); }
void wm_minimize(Win *w) { minimize(w); }

void wm_set_fullscreen(Win *w, int on)
{
    if (!on == !w->fullscreen)
        return;
    damage_win(w);
    if (on) {
        w->restore = w->r;
        w->fullscreen = 1;
        w->r = (Rect){ 0, 0, SCREEN_W, SCREEN_H + TH(w) };
        w->r.y = -TH(w);
        surf_resize(&w->content, SCREEN_W, SCREEN_H);
    } else {
        w->fullscreen = 0;
        w->r = w->restore;
        surf_resize(&w->content, w->r.w, w->r.h - TH(w));
    }
    if (w->app->resize)
        w->app->resize(w);
    wm_damage_all();
}

/* İstemci kendi isteğiyle taşındı/boyutlandı */
void wm_move_win(Win *w, Rect frame)
{
    damage_win(w);
    int resized = frame.w != w->r.w || frame.h != w->r.h;
    w->r = frame;
    if (resized)
        surf_resize(&w->content, maxi(frame.w, 1), maxi(frame.h - TH(w), 1));
    damage_win(w);
}

void wm_win_damage(Win *w, Rect part)
{
    if (w->minimized)
        return;
    Rect cr = wm_content_rect(w);
    wm_damage((Rect){ cr.x + part.x, cr.y + part.y, part.w, part.h });
}

/* ------------------------------------------------------------------ */
/* Ana döngü                                                           */
/* ------------------------------------------------------------------ */

/* giriş yapıldı: karşılama penceresi canlı kipte her açılışta, kalıcı depolamada yalnızca ilk kez */
static void session_start(void)
{
    if (axsde_x11)   /* Linux Mint: AxsOS karşılama penceresi (depolama vb.) burada anlamsız */
        return;
    const char *mark = "/root/.config/axsde-hosgeldin";
    if (access("/run/axs-kalici", F_OK) != 0 || access(mark, F_OK) != 0) {
        wm_open(&APP_ABOUT, "welcome");
        mkdir("/root/.config", 0755);
        FILE *mf = fopen(mark, "w");
        if (mf)
            fclose(mf);
    }
}

static volatile sig_atomic_t got_term;
static void on_term(int sig) { (void)sig; got_term = 1; }

static void tick(void)
{
    update_clock();
    long t = now_ms();
    int changed = 0;
    for (int i = 0; i < nnotif; i++)
        if (notifs[i].until <= t) {
            memmove(&notifs[i], &notifs[i + 1], sizeof(Notif) * (nnotif - i - 1));
            nnotif--;
            i--;
            changed = 1;
        }
    if (changed)
        for (int i = 0; i < 5; i++)
            wm_damage(rect_inset(notif_rect(i), -24));
    for (int i = 0; i < nwins; i++)
        if (wins[i]->app->tick)
            wins[i]->app->tick(wins[i]);
    desktop_tick();
    clip_tick();
    login_tick();
    shutdown_tick();
    plat_tick();
}

/* ------------------------------------------------------------------ */
/* Ölçüm kipi: axsde --bench                                           */
/* Ekran olmadan gerçek olay yollarını çalıştırıp kare sürelerini yazar */
/* ------------------------------------------------------------------ */

static double bench_frame(void)
{
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    compose();
    clock_gettime(CLOCK_MONOTONIC, &b);
    return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
}

static void bench_report(const char *name, double total, int n)
{
    printf("  %-34s %7.2f ms/kare  (%d kare)\n", name, total / n, n);
    fflush(stdout);
}

static int bench_main(void)
{
    SCREEN_W = 1280;
    SCREEN_H = 800;
    if (font_init() < 0)
        return 1;
    config_load();
    apps_scan();
    screen = surf_new(SCREEN_W, SCREEN_H);
    mouse_x = 640;
    mouse_y = 400;
    make_wallpaper();
    wm_damage_all();
    compose();
    wm_open(&APP_ABOUT, "welcome");
    wm_open(&APP_MONITOR, NULL);
    wm_open(&APP_STUDIO, NULL);
    Win *term = wm_open(&APP_TERMINAL, NULL);
    compose();
    const char *shot = getenv("AXSDE_BENCH_SHOT");
    if (shot) {
        FILE *f = fopen(shot, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
            for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
                uint32_t p = screen.px[i];
                fputc((p >> 16) & 255, f);
                fputc((p >> 8) & 255, f);
                fputc(p & 255, f);
            }
            fclose(f);
        }
    }
    printf("AxsDE ölçüm (1280x800, 4 pencere):\n");

    double t = 0;
    int n = 10;
    for (int i = 0; i < n; i++) {
        wm_damage_all();
        t += bench_frame();
    }
    bench_report("tam ekran yeniden çizim", t, n);

    /* imleç: masaüstü üzerinde gezinme */
    t = 0;
    n = 200;
    for (int i = 0; i < n; i++) {
        MouseEv e = { M_MOVE, 1100 + (i % 40), 300 + (i % 60), 0, 0, 0 };
        wm_on_mouse(&e);
        t += bench_frame();
    }
    bench_report("fare hareketi (masaüstü)", t, n);

    /* imleç: pencere üzerinde gezinme */
    t = 0;
    for (int i = 0; i < n; i++) {
        MouseEv e = { M_MOVE, term->r.x + 100 + (i % 200), term->r.y + 120 + (i % 100), 0, 0, 0 };
        wm_on_mouse(&e);
        t += bench_frame();
    }
    bench_report("fare hareketi (pencere üstü)", t, n);

    /* pencere sürükleme */
    MouseEv d = { M_DOWN, term->r.x + 200, term->r.y + 15, 1, 0, 1 };
    wm_on_mouse(&d);
    t = 0;
    n = 100;
    for (int i = 0; i < n; i++) {
        MouseEv e = { M_MOVE, d.x + (i % 50) * 6, d.y + (i % 30) * 4, 0, 0, 0 };
        wm_on_mouse(&e);
        t += bench_frame();
    }
    MouseEv u = { M_UP, d.x, d.y, 1, 0, 1 };
    wm_on_mouse(&u);
    bench_report("pencere sürükleme", t, n);

    /* terminal çıktısı */
    t = 0;
    n = 100;
    wm_focus(term);
    compose();
    for (int i = 0; i < n; i++) {
        char line[64];
        snprintf(line, sizeof line, "satir %d: merhaba AxsOS\r\n", i);
        struct { Term *t; } *ts = term->st;
        term_feed(ts->t, line, (int)strlen(line));
        term->dirty = 1;
        t += bench_frame();
    }
    bench_report("terminal satır çıktısı", t, n);

    /* editörde yazma */
    Win *st = wm_find(&APP_STUDIO);
    wm_focus(st);
    compose();
    t = 0;
    n = 60;
    for (int i = 0; i < n; i++) {
        KeyEv k = { 30 /* KEY_A */, 'a', 0, 1 };
        wm_on_key(&k);
        t += bench_frame();
    }
    bench_report("Axs Stüdyo'da yazma", t, n);

    /* boyutlandırma */
    MouseEv rd = { M_DOWN, st->r.x + st->r.w - 5, st->r.y + st->r.h - 5, 1, 0, 1 };
    wm_on_mouse(&rd);
    t = 0;
    n = 30;
    for (int i = 0; i < n; i++) {
        MouseEv e = { M_MOVE, rd.x - (i % 15) * 8, rd.y - (i % 15) * 5, 0, 0, 0 };
        wm_on_mouse(&e);
        t += bench_frame();
    }
    MouseEv ru = { M_UP, rd.x, rd.y, 1, 0, 1 };
    wm_on_mouse(&ru);
    bench_frame();
    bench_report("pencere boyutlandırma", t, n);

    /* başlatıcı */
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    open_launcher();
    compose();
    clock_gettime(CLOCK_MONOTONIC, &b);
    bench_report("başlatıcıyı açma", (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6, 1);
    close_launcher();
    compose();
    while (nwins)
        wm_close(wins[nwins - 1]);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--bench"))
        return bench_main();
    if (argc > 1 && (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version"))) {
        printf("axsde %s\n", AXSDE_VERSION);
        return 0;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGHUP, on_term);
    setenv("HOME", getenv("HOME") ? getenv("HOME") : "/root", 0);
    setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 0);

    if (font_init() < 0)
        return 1;
    if (fb_open() < 0)
        return 1;
    config_load();
    screen = surf_new(SCREEN_W, SCREEN_H);
    mouse_x = SCREEN_W / 2;
    mouse_y = SCREEN_H / 2;
    make_wallpaper();
    if (input_init() < 0)
        fprintf(stderr, "axsde: giriş aygıtı bulunamadı\n");
    apps_scan();
    clip_init();
    desktop_init();
    if (ext_init() < 0)
        fprintf(stderr, "axsde: uygulama soketi açılamadı\n");
    plat_start();
    update_clock();
    update_net();
    wm_damage_all();
    compose();

    /* önce giriş (ilk açılışta hesap oluşturma), sonra oturum */
    login_start(session_start);

    long next_tick = now_ms() + 250, next_net = now_ms() + 5000, next_scan = now_ms() + 3000;
    while (quit_code < 0 && !got_term) {
        compose();
        int busy = plat_sync();
        struct pollfd pfd[64];
        int kind[64]; /* -1 giriş, -2 dış uygulama soketi, >0 pencere kimliği */
        int n = 0;
        int ifd[16];
        int ni = input_fds(ifd, 16);
        for (int i = 0; i < ni; i++) {
            pfd[n] = (struct pollfd){ ifd[i], POLLIN, 0 };
            kind[n++] = -1;
        }
        if (clip_fd() >= 0) {
            pfd[n] = (struct pollfd){ clip_fd(), POLLIN, 0 };
            kind[n++] = -3;
        }
        int efd[20];
        int ne = ext_fds(efd, 20);
        for (int i = 0; i < ne && n < 60; i++) {
            pfd[n] = (struct pollfd){ efd[i], POLLIN, 0 };
            kind[n++] = -2;
        }
        for (int i = 0; i < nwins && n < 60; i++) {
            if (!wins[i]->app->fds)
                continue;
            int fds[4];
            int k = wins[i]->app->fds(wins[i], fds, 4);
            for (int j = 0; j < k && n < 60; j++) {
                pfd[n] = (struct pollfd){ fds[j], POLLIN, 0 };
                kind[n++] = wins[i]->id;
            }
        }
        long t = now_ms();
        int timeout = busy ? 0 : (int)maxi(0, (int)(next_tick - t));
        int r = poll(pfd, n, timeout);
        if (r < 0 && errno != EINTR)
            break;
        for (int i = 0; r > 0 && i < n; i++) {
            if (!(pfd[i].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            if (kind[i] == -1) {
                input_read(pfd[i].fd);
            } else if (kind[i] == -2) {
                ext_io(pfd[i].fd);
            } else if (kind[i] == -3) {
                clip_io();
            } else {
                for (int j = 0; j < nwins; j++)
                    if (wins[j]->id == kind[i] && wins[j]->app->io) {
                        wins[j]->app->io(wins[j], pfd[i].fd);
                        break;
                    }
            }
        }
        t = now_ms();
        if (t >= next_tick) {
            next_tick = t + 250;
            tick();
        }
        if (t >= next_net) {
            next_net = t + 10000;
            update_net();
        }
        if (t >= next_scan) {
            next_scan = t + 3000;
            input_rescan();
        }
        /* kapanması istenen pencereler */
        for (int i = 0; i < nwins; i++)
            if (wins[i]->closing) {
                wm_close(wins[i]);
                i--;
            }
    }
    while (nwins)
        wm_close(wins[nwins - 1]);
    fb_close();
    return quit_code < 0 ? 0 : quit_code;
}
