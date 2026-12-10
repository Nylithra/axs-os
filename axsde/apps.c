/* AxsDE - uygulama kaydı: yerleşik uygulamalar + marketten kurulan .app kayıtları */
#define _GNU_SOURCE
#include "axsde.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_APPS 512
AppEntry APPS[MAX_APPS];
int n_apps;

static void add_builtin(const App *a, const char *cat)
{
    AppEntry *e = &APPS[n_apps++];
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "%s", a->id);
    snprintf(e->name, sizeof e->name, "%s", a->name);
    snprintf(e->desc, sizeof e->desc, "%s", a->desc);
    snprintf(e->category, sizeof e->category, "%s", cat);
    e->builtin = a;
}

/* .app dosyası: anahtar=değer satırları (name, exec, icon, category, desc, ext) */
static void add_file(const char *path, const char *stem)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    AppEntry e;
    memset(&e, 0, sizeof e);
    snprintf(e.id, sizeof e.id, "%s", stem);
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#')
            continue;
        *eq = 0;
        const char *v = eq + 1;
        if (!strcmp(line, "name")) snprintf(e.name, sizeof e.name, "%s", v);
        else if (!strcmp(line, "exec")) snprintf(e.exec, sizeof e.exec, "%s", v);
        else if (!strcmp(line, "icon")) snprintf(e.icon, sizeof e.icon, "%s", v);
        else if (!strcmp(line, "category")) snprintf(e.category, sizeof e.category, "%s", v);
        else if (!strcmp(line, "desc")) snprintf(e.desc, sizeof e.desc, "%s", v);
        else if (!strcmp(line, "ext")) snprintf(e.exts, sizeof e.exts, "%s", v);
    }
    fclose(f);
    if (!e.name[0] || !e.exec[0] || n_apps >= MAX_APPS)
        return;
    APPS[n_apps++] = e;
}

/* ------------------------------------------------------------------ */
/* Linux Mint: /usr/share/applications/ *.desktop ve simge temaları      */
/* ------------------------------------------------------------------ */

static int dir_exists(const char *p)
{
    return access(p, F_OK) == 0;
}

/* Simge adını dosyaya çevir: AxsOS teması önce, sonra Mint-Y, Yaru, Adwaita, hicolor, pixmaps */
static int find_icon(const char *name, char *out, size_t n)
{
    if (!name || !*name)
        return 0;
    if (name[0] == '/') {
        snprintf(out, n, "%s", name);
        return dir_exists(out);
    }
    static const char *themes[] = { "AxsOS", "Mint-Y", "Mint-L", "Papirus", "Yaru", "Adwaita", "hicolor", "Humanity" };
    static const char *subs[] = { "48x48/apps", "apps/48", "64x64/apps", "apps/64", "128x128/apps", "256x256/apps",
                                  "scalable/apps", "apps/scalable", "96x96/apps", "32x32/apps", "512x512/apps",
                                  "48x48/places", "places/48", "48x48/devices", "48x48/mimetypes", "48x48/categories" };
    static const char *exts[] = { ".png", ".svg" };
    char roots[3][256];
    snprintf(roots[0], sizeof roots[0], "%s/.local/share/icons", getenv("HOME") ? getenv("HOME") : "/root");
    snprintf(roots[1], sizeof roots[1], "/usr/share/icons");
    snprintf(roots[2], sizeof roots[2], "/var/lib/flatpak/exports/share/icons");
    for (size_t t = 0; t < sizeof themes / sizeof themes[0]; t++)
        for (int r = 0; r < 3; r++) {
            char td[300];
            snprintf(td, sizeof td, "%s/%s", roots[r], themes[t]);
            if (!dir_exists(td))
                continue;
            for (size_t s = 0; s < sizeof subs / sizeof subs[0]; s++)
                for (int e = 0; e < 2; e++) {
                    if (e == 1 && !axsde_x11)
                        continue;   /* SVG yalnızca Mint'te (librsvg) */
                    snprintf(out, n, "%s/%s/%s%s", td, subs[s], name, exts[e]);
                    if (dir_exists(out))
                        return 1;
                }
        }
    for (int e = 0; e < 2; e++) {
        snprintf(out, n, "/usr/share/pixmaps/%s%s", name, exts[e]);
        if (dir_exists(out))
            return 1;
    }
    return 0;
}

static int in_list(const char *list, const char *item)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *t = strtok(buf, ";"); t; t = strtok(NULL, ";"))
        if (!strcmp(t, item))
            return 1;
    return 0;
}

static int in_path(const char *prog)
{
    if (strchr(prog, '/'))
        return access(prog, X_OK) == 0;
    const char *path = getenv("PATH") ? getenv("PATH") : "/usr/bin:/bin";
    char buf[1024], p[512];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *t = strtok(buf, ":"); t; t = strtok(NULL, ":")) {
        snprintf(p, sizeof p, "%s/%s", t, prog);
        if (access(p, X_OK) == 0)
            return 1;
    }
    return 0;
}

static const char *category_tr(const char *cats)
{
    static const struct { const char *k, *v; } M[] = {
        { "Game", "Oyunlar" }, { "Development", "Geliştirme" }, { "Office", "Ofis" }, { "Graphics", "Grafik" },
        { "AudioVideo", "Ses ve Video" }, { "Audio", "Ses ve Video" }, { "Video", "Ses ve Video" },
        { "Network", "İnternet" }, { "WebBrowser", "İnternet" }, { "Education", "Eğitim" },
        { "Science", "Eğitim" }, { "Settings", "Ayarlar" }, { "System", "Sistem" }, { "Utility", "Araçlar" },
    };
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++)
        if (in_list(cats, M[i].k))
            return M[i].v;
    return "Diğer";
}

static void add_desktop(const char *path, const char *stem)
{
    for (int i = 0; i < n_apps; i++)   /* kullanıcının kopyası öncelikli */
        if (!strcmp(APPS[i].id, stem))
            return;
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    AppEntry e;
    memset(&e, 0, sizeof e);
    snprintf(e.id, sizeof e.id, "%s", stem);
    char name[64] = "", name_tr[64] = "", com[160] = "", com_tr[160] = "", gen_tr[64] = "";
    char type[32] = "", cats[256] = "", only[128] = "", notin[128] = "", tryexec[256] = "", icon[128] = "";
    char kw[96] = "", kw_tr[96] = "";
    int nodisp = 0, hidden = 0, in_main = 0;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '[') {
            in_main = !strcmp(line, "[Desktop Entry]");
            continue;
        }
        if (!in_main || line[0] == '#')
            continue;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "Type")) snprintf(type, sizeof type, "%s", v);
        else if (!strcmp(k, "Name")) snprintf(name, sizeof name, "%s", v);
        else if (!strcmp(k, "Name[tr]")) snprintf(name_tr, sizeof name_tr, "%s", v);
        else if (!strcmp(k, "GenericName[tr]")) snprintf(gen_tr, sizeof gen_tr, "%s", v);
        else if (!strcmp(k, "Comment")) snprintf(com, sizeof com, "%s", v);
        else if (!strcmp(k, "Comment[tr]")) snprintf(com_tr, sizeof com_tr, "%s", v);
        else if (!strcmp(k, "Exec")) snprintf(e.exec, sizeof e.exec, "%s", v);
        else if (!strcmp(k, "TryExec")) snprintf(tryexec, sizeof tryexec, "%s", v);
        else if (!strcmp(k, "Icon")) snprintf(icon, sizeof icon, "%s", v);
        else if (!strcmp(k, "Categories")) snprintf(cats, sizeof cats, "%s", v);
        else if (!strcmp(k, "OnlyShowIn")) snprintf(only, sizeof only, "%s", v);
        else if (!strcmp(k, "NotShowIn")) snprintf(notin, sizeof notin, "%s", v);
        else if (!strcmp(k, "StartupWMClass")) snprintf(e.wmclass, sizeof e.wmclass, "%s", v);
        else if (!strcmp(k, "Keywords")) snprintf(kw, sizeof kw, "%s", v);
        else if (!strcmp(k, "Keywords[tr]")) snprintf(kw_tr, sizeof kw_tr, "%s", v);
        else if (!strcmp(k, "NoDisplay")) nodisp = !strcmp(v, "true");
        else if (!strcmp(k, "Hidden")) hidden = !strcmp(v, "true");
        else if (!strcmp(k, "Terminal")) e.terminal = !strcmp(v, "true");
    }
    fclose(f);
    if (strcmp(type, "Application") || nodisp || hidden || !e.exec[0] || n_apps >= MAX_APPS)
        return;
    if (only[0] && !in_list(only, "X-Cinnamon") && !in_list(only, "AxsDE") && !in_list(only, "GNOME"))
        return;
    if (in_list(notin, "AxsDE") || in_list(notin, "X-Cinnamon"))
        return;
    if (tryexec[0] && !in_path(tryexec))
        return;
    snprintf(e.name, sizeof e.name, "%s", name_tr[0] ? name_tr : name);
    snprintf(e.desc, sizeof e.desc, "%s", com_tr[0] ? com_tr : com[0] ? com : gen_tr);
    snprintf(e.keywords, sizeof e.keywords, "%s", kw_tr[0] ? kw_tr : kw);
    snprintf(e.category, sizeof e.category, "%s", category_tr(cats));
    if (!find_icon(icon, e.icon, sizeof e.icon))
        e.icon[0] = 0;
    e.xapp = 1;
    if (e.name[0])
        APPS[n_apps++] = e;
}

static void scan_desktop_dir(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        size_t l = strlen(de->d_name);
        if (l < 9 || strcmp(de->d_name + l - 8, ".desktop"))
            continue;
        char path[768], stem[64];
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        snprintf(stem, sizeof stem, "%.*s", (int)(l - 8), de->d_name);
        add_desktop(path, stem);
    }
    if (d)
        closedir(d);
}

void apps_scan(void)
{
    n_apps = 0;
    add_builtin(&APP_TERMINAL, "Sistem");
    add_builtin(&APP_FILES, "Sistem");
    add_builtin(&APP_STUDIO, "Geliştirme");
    if (!axsde_x11)
        add_builtin(&APP_PACKAGES, "Sistem");   /* Mint'te yerine Yazılım Yöneticisi */
    add_builtin(&APP_MONITOR, "Sistem");
    add_builtin(&APP_SETTINGS, "Sistem");
    if (!axsde_x11)
        add_builtin(&APP_ABOUT, "Sistem");
    int nb = n_apps;
    DIR *d = opendir(APPS_DIR);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        size_t l = strlen(de->d_name);
        if (l < 5 || strcmp(de->d_name + l - 4, ".app"))
            continue;
        char path[512], stem[64];
        snprintf(path, sizeof path, APPS_DIR "/%s", de->d_name);
        snprintf(stem, sizeof stem, "%.*s", (int)(l - 4), de->d_name);
        add_file(path, stem);
    }
    if (d)
        closedir(d);
    if (axsde_x11) {
        char p[512];
        snprintf(p, sizeof p, "%s/.local/share/applications", getenv("HOME") ? getenv("HOME") : "/root");
        scan_desktop_dir(p);
        scan_desktop_dir("/usr/local/share/applications");
        scan_desktop_dir("/usr/share/applications");
        scan_desktop_dir("/var/lib/flatpak/exports/share/applications");
        snprintf(p, sizeof p, "%s/.local/share/flatpak/exports/share/applications", getenv("HOME") ? getenv("HOME") : "/root");
        scan_desktop_dir(p);
        scan_desktop_dir("/var/lib/snapd/desktop/applications");
    }
    /* dış uygulamaları ada göre sırala (yerleşikler başta kalır) */
    for (int i = nb + 1; i < n_apps; i++) {
        AppEntry k = APPS[i];
        int j = i - 1;
        while (j >= nb && strcasecmp(APPS[j].name, k.name) > 0) {
            APPS[j + 1] = APPS[j];
            j--;
        }
        APPS[j + 1] = k;
    }
}

AppEntry *apps_find(const char *id)
{
    for (int i = 0; i < n_apps; i++)
        if (!strcmp(APPS[i].id, id))
            return &APPS[i];
    return NULL;
}

AppEntry *apps_for_file(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot)
        return NULL;
    dot++;
    for (int i = 0; i < n_apps; i++) {
        if (!APPS[i].exts[0])
            continue;
        char buf[64];
        snprintf(buf, sizeof buf, "%s", APPS[i].exts);
        for (char *t = strtok(buf, ","); t; t = strtok(NULL, ","))
            if (!strcasecmp(t, dot))
                return &APPS[i];
    }
    return NULL;
}

/* .desktop Exec satırını sözcüklere ayır, %f/%u alan kodlarını doldur */
static int exec_argv(const char *exec, const char *arg, char *buf, size_t bn, char **argv, int max)
{
    int n = 0;
    size_t bi = 0;
    const char *p = exec;
    while (*p && n < max - 1) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        char *start = buf + bi;
        int quoted = 0;
        while (*p && (quoted || *p != ' ') && bi < bn - 2) {
            if (*p == '"') { quoted = !quoted; p++; continue; }
            if (*p == '\\' && p[1]) { p++; buf[bi++] = *p++; continue; }
            buf[bi++] = *p++;
        }
        buf[bi++] = 0;
        if (start[0] == '%' && start[1] && !start[2]) {
            char c = start[1];
            if ((c == 'f' || c == 'F' || c == 'u' || c == 'U') && arg && *arg)
                argv[n++] = (char *)arg;
            continue;   /* %c %k %i ve boş alanlar atlanır */
        }
        argv[n++] = start;
    }
    argv[n] = NULL;
    return n;
}

static void exec_xapp(const AppEntry *a, const char *arg)
{
    if (a->terminal) {
        wm_run_in_terminal(a->exec, a->name);
        return;
    }
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            setsid();
            for (int sig = 1; sig < 32; sig++)
                signal(sig, SIG_DFL);
            for (int fd = 3; fd < 1024; fd++)
                close(fd);
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0)
                dup2(nul, 0);
            char log[300];
            snprintf(log, sizeof log, "%s/axsde-%s.log", getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp", a->id);
            int lf = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (lf >= 0) {
                dup2(lf, 1);
                dup2(lf, 2);
            }
            if (getenv("HOME") && chdir(getenv("HOME")) < 0) { /* yok say */ }
            char buf[1024], *argv[64];
            if (exec_argv(a->exec, arg, buf, sizeof buf, argv, 64) > 0)
                execvp(argv[0], argv);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
}

int app_launch(const AppEntry *a, const char *arg)
{
    if (a->builtin)
        return wm_open(a->builtin, arg) ? 0 : -1;
    if (a->xapp) {
        exec_xapp(a, arg);
        return 0;
    }
    if (access(a->exec, X_OK) != 0) {
        wm_notify(a->name, "Uygulama dosyası bulunamadı", IC_ABOUT);
        return -1;
    }
    /* çift fork: süreç init'e devredilir, zombi kalmaz */
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            setsid();
            for (int sig = 1; sig < 32; sig++)
                signal(sig, SIG_DFL);
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) {
                dup2(nul, 0);
                char log[128];
                snprintf(log, sizeof log, "/tmp/%s.log", a->id);
                int lf = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                dup2(lf >= 0 ? lf : nul, 1);
                dup2(lf >= 0 ? lf : nul, 2);
            }
            /* masaüstünün açık dosyalarını (DRM, giriş aygıtları, soketler) devretme */
            for (int fd = 3; fd < 1024; fd++)
                close(fd);
            setenv("AXSDE_APP_ID", a->id, 1);
            if (getenv("HOME") && chdir(getenv("HOME")) < 0) { /* yok say */ }
            execl(a->exec, a->exec, arg, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
    return 0;
}

void app_draw_icon(Surf *s, const AppEntry *a, int x, int y, int size)
{
    if (a->builtin) {
        draw_icon(s, a->builtin->icon, x, y, size);
        return;
    }
    const Surf *ic = icon_png(a->icon, size);
    if (ic)
        blit_alpha(s, x, y, ic);
    else
        draw_icon(s, IC_EXEC, x, y, size);
}

void win_draw_icon(Surf *s, Win *w, int x, int y, int size)
{
    if (w->entry)
        app_draw_icon(s, w->entry, x, y, size);
    else
        draw_icon(s, w->app->icon, x, y, size);
}

const char *win_app_name(Win *w)
{
    return w->app_name[0] ? w->app_name : w->app->name;
}
