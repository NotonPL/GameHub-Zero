#include "gz_display.h"
#include "gz_i18n.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/fb.h>
#include <linux/kd.h>          /* KDSETMODE: wyłącz konsolę fbcon na czas gry */

static int is_external_name(const char *name) {
    /* karty: card0-HDMI-A-1, card0-DP-1, card0-VGA-1… */
    return strcasestr(name, "HDMI") != NULL ||
           strstr(name, "-DP-") != NULL ||
           strcasestr(name, "VGA") != NULL ||
           strcasestr(name, "DisplayPort") != NULL;
}

int gz_display_scan(gz_display *d) {
    char path[512];
    snprintf(path, sizeof path, "%s/class/drm", d->sysfs);
    DIR *dir = opendir(path);
    if (!dir) {
        /* brak sysfs DRM (np. testy bez mocka) — bez zmian */
        return 0;
    }
    int prev = d->hdmi_connected;
    d->hdmi_connected = 0;
    d->nconn = 0;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (!strchr(e->d_name, '-')) continue;          /* to nie connector */
        if (!gz_starts_with(e->d_name, "card")) continue;
        if (strcasestr(e->d_name, "writeback")) continue;
        char sfile[600];
        snprintf(sfile, sizeof sfile, "%s/class/drm/%s/status", d->sysfs, e->d_name);
        char *st = NULL;
        if (gz_read_file(sfile, &st, NULL) != 0) continue;
        gz_trim(st);
        int connected = strcmp(st, "connected") == 0;
        free(st);
        if (!connected) continue;
        if (is_external_name(e->d_name)) {
            d->hdmi_connected = 1;
            if (d->nconn < GZ_MAX_CONNECTORS)
                snprintf(d->connectors[d->nconn++], sizeof d->connectors[0], "%s", e->d_name);
        }
    }
    closedir(dir);
    if (d->hdmi_connected != prev) {
        GZ_INFO("display: HDMI %s", d->hdmi_connected ? "podłączony" : "odłączony");
        return 1;
    }
    return 0;
}

int gz_display_init(gz_display *d, const char *sysfs_root) {
    memset(d, 0, sizeof *d);
    d->fb_fd = -1;
    d->uevent_fd = -1;
    snprintf(d->prefer, sizeof d->prefer, "auto");
    const char *root = sysfs_root;
    if (!root) root = getenv("GZ_SYSFS_ROOT");
    if (!root) root = "/sys";
    snprintf(d->sysfs, sizeof d->sysfs, "%s", root);
    gz_display_scan(d);
    return 0;
}

int gz_display_open_uevent(gz_display *d) {
    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
                    NETLINK_KOBJECT_UEVENT);
    if (fd < 0) {
        GZ_WARN("display: brak netlink uevent (%s) — okresowy skan", strerror(errno));
        return -1;
    }
    struct sockaddr_nl sa;
    memset(&sa, 0, sizeof sa);
    sa.nl_family = AF_NETLINK;
    sa.nl_groups = 1;                 /* kernel events */
    sa.nl_pid = 0;
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        GZ_WARN("display: bind uevent: %s", strerror(errno));
        close(fd);
        return -1;
    }
    d->uevent_fd = fd;
    d->uevent_ok = 1;
    return 0;
}

int gz_display_wait(gz_display *d, int timeout_ms) {
    int changed = 0;
    if (d->uevent_fd >= 0) {
        struct pollfd p = { d->uevent_fd, POLLIN, 0 };
        int pr = poll(&p, 1, timeout_ms);
        if (pr > 0 && (p.revents & POLLIN)) {
            char buf[4096];
            int drm_seen = 0;
            for (;;) {
                ssize_t n = recv(d->uevent_fd, buf, sizeof buf - 1, 0);
                if (n <= 0) break;
                buf[n] = 0;
                if (strcasestr(buf, "drm") || strcasestr(buf, "hdmi") ||
                    strcasestr(buf, "connector"))
                    drm_seen = 1;
            }
            if (drm_seen) changed = gz_display_scan(d);
        }
    } else if (timeout_ms > 0) {
        struct pollfd dummy = { -1, POLLIN, 0 };
        poll(&dummy, 1, timeout_ms);
    }
    return changed;
}

/* ---------------- framebuffer ---------------- */

static void fb_detach(gz_display *d) {
    if (d->fb_mem && d->fb_mem != (unsigned char *)d->sim_fb)
        munmap(d->fb_mem, d->fb_len);
    if (d->fb_fd >= 0) close(d->fb_fd);
    free(d->sim_fb);
    d->fb_fd = -1;
    d->fb_mem = NULL;
    d->sim_fb = NULL;
    d->fb_len = 0;
    d->is_sim = 0;
    d->on_external = 0;
}

/* Tryb konsoli (KD_GRAPHICS = fbcon nie rysuje kursora/odświeża ekran —
 * źródło „migającego” ekranu przy HDMI). Próba na fb, fallback na tty0;
 * błędy ignorowane (brak uprawnień / brak VT nie może blokować startu). */
static void fb_set_kd(gz_display *d, int mode) {
    if (d->fb_fd >= 0 && ioctl(d->fb_fd, KDSETMODE, mode) == 0) return;
    int t = open("/dev/tty0", O_RDWR);
    if (t >= 0) { ioctl(t, KDSETMODE, mode); close(t); }
}

static int fb_attach(gz_display *d, const char *path, int external) {
    int fd = open(path, O_RDWR);
    if (fd < 0) return -1;
    struct fb_var_screeninfo v;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) != 0) { close(fd); return -1; }
    struct fb_fix_screeninfo f;
    memset(&f, 0, sizeof f);
    ioctl(fd, FBIOGET_FSCREENINFO, &f);
    /* rozmiar mapowania: smem_len z FSCREENINFO, a gdy ioctl go nie zwrócił
     * (starsze sterowniki) — wylicz z trybu. Wcześniej fallback 4096 B kończył
     * się zapisem POZA mapowaniem przy większym fb (SIGSEGV). */
    size_t len = f.smem_len;
    if (len == 0)
        len = (size_t)v.xres * v.yres * (v.bits_per_pixel ? v.bits_per_pixel : 16) / 8;
    if (len < (size_t)v.xres * v.yres) { close(fd); return -1; }  /* bez sensu */
    void *mem = mmap(NULL, len,
                     PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) { close(fd); return -1; }
    d->fb_fd = fd;
    d->fb_mem = mem;
    d->fb_w = (int)v.xres;
    d->fb_h = (int)v.yres;
    d->fb_bpp = (int)v.bits_per_pixel;
    d->fb_len = len;
    d->on_external = external;
    snprintf(d->fb_path, sizeof d->fb_path, "%s", path);
    fb_set_kd(d, KD_GRAPHICS);   /* konsola nie odświeża się pod UI */
    GZ_INFO("display: framebuffer %s %dx%d %dbpp%s", path, d->fb_w, d->fb_h,
            d->fb_bpp, external ? " (HDMI)" : "");
    return 0;
}

static void fb_sim(gz_display *d) {
    d->is_sim = 1;
    d->fb_fd = -1;
    d->fb_mem = NULL;
    d->on_external = 0;
    d->fb_w = 320;
    d->fb_h = 170;
    {
        /* GZ_SIM_SIZE=640x360 — symulacja HDMI (UI w skali 2) w testach */
        const char *e = getenv("GZ_SIM_SIZE");
        int w = 0, h = 0;
        if (e && sscanf(e, "%dx%d", &w, &h) == 2 && w >= 160 && h >= 120) {
            d->fb_w = w;
            d->fb_h = h;
        }
    }
    d->fb_bpp = 16;
    d->sim_fb = gz_xcalloc((size_t)d->fb_w * d->fb_h, sizeof(uint16_t));
    GZ_WARN("display: brak framebuffera — bufor symulowany %dx%d", d->fb_w, d->fb_h);
}

/* Drugi framebuffer (wirtualny ekran TV przy HDMI) — wykrywany DYNAMICZNIE
 * z sysfs class/graphics; ścieżka budowana z nazwy węzła, bez cyfr w kodzie
 * (kontrakt: nie zakładać fb0/fb1 — numer się zmienia). */
static int fb_find_external(char *out, size_t n, const char *panel,
                            const char *sysfs) {
    char dirp[320];
    snprintf(dirp, sizeof dirp, "%s/class/graphics", sysfs);
    DIR *dp = opendir(dirp);
    if (!dp) return -1;
    char panelreal[512];
    if (!realpath(panel, panelreal))
        snprintf(panelreal, sizeof panelreal, "%s", panel);
    struct dirent *e;
    int rc = -1;
    while ((e = readdir(dp))) {
        if (strncmp(e->d_name, "fb", 2) != 0) continue;
        char dev[160];
        snprintf(dev, sizeof dev, "/dev/%s", e->d_name);
        char real[512];
        if (realpath(dev, real) && !strcmp(real, panelreal)) continue;
        snprintf(out, n, "%s", dev);
        rc = 0;
        break;
    }
    closedir(dp);
    return rc;
}

/* Kontrakt Gh0stOS („The screen"): ścieżka = $LV_LINUX_FBDEV_DEVICE →
 * /dev/fb_lcd; na TV driver podstawia wirtualny ekran — przy HDMI
 * dokładamy drugi fb wykryty w sysfs, jeśli jest większy od panelu. */
int gz_display_open_fb(gz_display *d) {
    fb_detach(d);
    const char *env = getenv("LV_LINUX_FBDEV_DEVICE");
    if (!env) env = getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    char path[128];
    snprintf(path, sizeof path, "%s", env ? env : "/dev/fb_lcd");
    if (!d->prefer[0]) snprintf(d->prefer, sizeof d->prefer, "auto");

    if (fb_attach(d, path, 0) != 0) {
        fb_sim(d);
        return 0;
    }
    d->on_external = 0;
    int panel_w = d->fb_w, panel_h = d->fb_h;
    if (!d->hdmi_connected || !strcmp(d->prefer, "panel")) return 0;

    char ext[160];
    if (fb_find_external(ext, sizeof ext, path, d->sysfs) != 0) {
        GZ_INFO("display: HDMI podłączony, brak drugiego fb — zostaję na panelu");
        return 0;
    }
    int fd = open(ext, O_RDWR);
    if (fd < 0) {
        GZ_INFO("display: %s nie otwiera się — zostaję na panelu", ext);
        return 0;
    }
    struct fb_var_screeninfo v;
    int bigger = ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0 &&
                 (int)v.xres > panel_w && (int)v.yres > panel_h;
    close(fd);
    if (!bigger) {
        GZ_INFO("display: %s nie jest większy od panelu — zostaję na panelu", ext);
        return 0;
    }
    fb_detach(d);
    if (fb_attach(d, ext, 1) != 0) {
        fb_attach(d, path, 0);          /* wracamy do panelu */
        return 0;
    }
    GZ_INFO("display: HDMI — obraz na %s (%dx%d)", ext, d->fb_w, d->fb_h);
    return 0;
}

int gz_display_reopen_fb(gz_display *d) {
    fb_detach(d);
    return gz_display_open_fb(d);
}

void gz_display_set_prefer(gz_display *d, const char *mode) {
    snprintf(d->prefer, sizeof d->prefer, "%s",
             mode && *mode ? mode : "auto");
}

int gz_display_refresh_modes(gz_display *d) {
    d->nmodes = 0;
    if (d->nconn <= 0) return 0;
    char path[600];
    snprintf(path, sizeof path, "%s/class/drm/%s/modes", d->sysfs,
             d->connectors[0]);
    char *text = NULL;
    if (gz_read_file(path, &text, NULL) != 0) return 0;
    char *save = NULL;
    for (char *ln = strtok_r(text, "\n", &save);
         ln && d->nmodes < GZ_MAX_MODES; ln = strtok_r(NULL, "\n", &save)) {
        gz_trim(ln);
        if (!strchr(ln, 'x')) continue;               /* tylko "WxH" */
        snprintf(d->modes[d->nmodes], sizeof d->modes[0], "%s", ln);
        d->nmodes++;
    }
    free(text);
    return d->nmodes;
}

int gz_display_apply_resolution(gz_display *d, const char *res) {
    if (!res || !strcmp(res, "auto")) return 0;        /* auto = bez zmian */
    int w = 0, h = 0;
    if (sscanf(res, "%dx%d", &w, &h) != 2 || w < 160 || h < 120) {
        GZ_WARN("display: nieznany tryb '%s'", res);
        return -1;
    }
    if (d->fb_fd < 0) {
        GZ_WARN("display: brak otwartego fb — tryb niezmieniony");
        return -1;
    }
    struct fb_var_screeninfo v;
    if (ioctl(d->fb_fd, FBIOGET_VSCREENINFO, &v) != 0) return -1;
    v.xres = (unsigned)w;
    v.yres = (unsigned)h;
    v.xres_virtual = (unsigned)w;
    v.yres_virtual = (unsigned)h;
    v.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
    if (ioctl(d->fb_fd, FBIOPUT_VSCREENINFO, &v) != 0) {
        GZ_WARN("display: FBIOPUT_VSCREENINFO %s: %s (wymaga uprawnień?)",
                res, strerror(errno));
        return -1;
    }
    struct fb_var_screeninfo v2;
    if (ioctl(d->fb_fd, FBIOGET_VSCREENINFO, &v2) == 0) {
        d->fb_w = (int)v2.xres;
        d->fb_h = (int)v2.yres;
    }
    GZ_INFO("display: tryb %dx%d ustawiony", d->fb_w, d->fb_h);
    return 0;
}

/* ---------------- presentacja (pełny ekran + ramka) ---------------- */

static void px_hline(uint16_t *dst, int dw, int dh, int x, int y, int w,
                     uint16_t c) {
    if (y < 0 || y >= dh) return;
    for (int i = 0; i < w; i++) {
        int xx = x + i;
        if (xx >= 0 && xx < dw) dst[y * dw + xx] = c;
    }
}

static void px_vline(uint16_t *dst, int dw, int dh, int x, int y, int h,
                     uint16_t c) {
    if (x < 0 || x >= dw) return;
    for (int i = 0; i < h; i++) {
        int yy = y + i;
        if (yy >= 0 && yy < dh) dst[yy * dw + x] = c;
    }
}

void gz_display_present(gz_display *d, const uint16_t *src, int sw, int sh) {
    if (!d || !src || sw <= 0 || sh <= 0) return;
    uint16_t *dst = gz_display_pixels(d);
    int dw = gz_display_w(d), dh = gz_display_h(d);
    if (!dst) return;
    if (dw == sw && dh == sh) {
        memcpy(dst, src, (size_t)sw * sh * sizeof(uint16_t));
    } else {
        /* rama: ciemny border wokół + akcent wokół obrazu (jak UI) */
        const uint16_t FRAME = 0x2124;   /* C_SEL */
        const uint16_t ACC = 0x3DDF;     /* C_ACC */
        const uint16_t BG = 0x10A2;      /* C_BG */
        for (size_t i = 0; i < (size_t)dw * dh; i++) dst[i] = FRAME;
        int scale = dw / sw < dh / sh ? dw / sw : dh / sh;
        int vw, vh, ox, oy;
        if (scale < 1) {                 /* fb mniejszy niż canvas: rozciągnij */
            vw = dw; vh = dh; ox = 0; oy = 0;
        } else {
            vw = sw * scale;
            vh = sh * scale;
            ox = (dw - vw) / 2;
            oy = (dh - vh) / 2;
            for (int y = oy; y < oy + vh; y++) {
                uint16_t *row = dst + y * dw;
                for (int x = ox; x < ox + vw; x++) row[x] = BG;
            }
        }
        for (int y = 0; y < vh; y++) {
            int sy = y * sh / vh;
            const uint16_t *srow = src + (size_t)sy * sw;
            uint16_t *row = dst + (size_t)(oy + y) * dw + ox;
            for (int x = 0; x < vw; x++) row[x] = srow[x * sw / vw];
        }
        /* akcent: prostokąt2 px wokół obrazu */
        px_hline(dst, dw, dh, ox - 2, oy - 2, vw + 4, ACC);
        px_hline(dst, dw, dh, ox - 2, oy + vh + 1, vw + 4, ACC);
        px_vline(dst, dw, dh, ox - 2, oy - 2, vh + 4, ACC);
        px_vline(dst, dw, dh, ox + vw + 1, oy - 2, vh + 4, ACC);
    }
    gz_display_flip(d);                  /*32bpp: konwersja pośrednia → fb */
}

/* Czerń na wyjściu PRZED zamknięciem: po wyjściu z launchera TV nie może
 * pokazywać „starego” kadru (wymaganie: launcher tylko gdy jest włączony).
 * Zero w pamieci fb = czerń w RGB565 i RGB888; skanowanie fb czyta
 * pamięć ciągle, więc wystarczy memset (sim pomijamy — i tak jest zwalniany). */
void gz_display_blank(gz_display *d) {
    if (!d || d->is_sim || !d->fb_mem || d->fb_len == 0) return;
    memset(d->fb_mem, 0, d->fb_len);
}

void gz_display_close(gz_display *d) {
    gz_display_blank(d);                 /* czarne wyjście zamiast starego UI */
    fb_set_kd(d, KD_TEXT);               /* oddaj konsolę fbconowi */
    if (d->uevent_fd >= 0) { close(d->uevent_fd); d->uevent_fd = -1; }
    if (d->fb_mem && d->fb_mem != (unsigned char *)d->sim_fb) {
        munmap(d->fb_mem, d->fb_len);
        d->fb_mem = NULL;
    }
    if (d->fb_fd >= 0) { close(d->fb_fd); d->fb_fd = -1; }
    free(d->sim_fb);
    d->sim_fb = NULL;
}

uint16_t *gz_display_pixels(gz_display *d) {
    if (d->is_sim) return d->sim_fb;
    /* framebuffer16bpp: traktujemy bezpośrednio; 32bpp: bufor pośredni w sim_fb */
    if (d->fb_bpp == 16 && d->fb_mem) return (uint16_t *)d->fb_mem;
    if (!d->sim_fb) {
        d->sim_fb = gz_xcalloc((size_t)d->fb_w * d->fb_h, sizeof(uint16_t));
        d->is_sim = 0; /* sim_fb jako bufor pośredni — flip konwertuje */
        /* zachowujemy is_sim=0, aby flip wiedział że trzeba skopiować */
    }
    return d->sim_fb;
}

int gz_display_w(const gz_display *d) { return d->fb_w ? d->fb_w : 320; }
int gz_display_h(const gz_display *d) { return d->fb_h ? d->fb_h : 170; }

void gz_display_flip(gz_display *d) {
    if (d->is_sim || !d->fb_mem || !d->sim_fb) return;   /* bufor = cel */
    size_t npx = (size_t)d->fb_w * d->fb_h;
    if (d->fb_bpp == 16) {
        memcpy(d->fb_mem, d->sim_fb, npx * 2);
    } else if (d->fb_bpp == 32) {
        uint32_t *dst = (uint32_t *)d->fb_mem;
        for (size_t i = 0; i < npx; i++) {
            uint16_t c = d->sim_fb[i];
            uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            dst[i] = 0xFF000000 | ((r << 3) << 16) | ((g << 2) << 8) | (b << 3);
        }
    }
}

const char *gz_display_state_name(const gz_display *d) {
    /* wcześniej na sztywno po polsku — przeciekało do angielskiego UI */
    return d->hdmi_connected ? T("HDMI connected", "HDMI podłączony")
                             : T("Panel only", "Tylko panel");
}
