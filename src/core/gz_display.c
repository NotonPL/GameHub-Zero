#include "gz_display.h"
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

int gz_display_open_fb(gz_display *d) {
    const char *env = getenv("LV_LINUX_FBDEV_DEVICE");
    if (!env) env = getenv("APPLAUNCH_LINUX_FBDEV_DEVICE");
    if (!env) env = "/dev/fb_lcd";
    snprintf(d->fb_path, sizeof d->fb_path, "%s", env);

    int fd = open(d->fb_path, O_RDWR);
    if (fd < 0) {
        GZ_WARN("display: nie można otworzyć %s (%s) — bufor symulowany 320x170",
                d->fb_path, strerror(errno));
        d->is_sim = 1;
        d->fb_w = 320;
        d->fb_h = 170;
        d->fb_bpp = 16;
        d->sim_fb = gz_xcalloc((size_t)d->fb_w * d->fb_h, sizeof(uint16_t));
        return 0;
    }
    struct fb_var_screeninfo v;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) != 0) {
        GZ_WARN("display: FBIOGET_VSCREENINFO: %s", strerror(errno));
        close(fd);
        d->is_sim = 1;
        d->fb_w = 320; d->fb_h = 170; d->fb_bpp = 16;
        d->sim_fb = gz_xcalloc((size_t)d->fb_w * d->fb_h, sizeof(uint16_t));
        return 0;
    }
    struct fb_fix_screeninfo f;
    ioctl(fd, FBIOGET_FSCREENINFO, &f);
    d->fb_fd = fd;
    d->fb_w = (int)v.xres;
    d->fb_h = (int)v.yres;
    d->fb_bpp = (int)v.bits_per_pixel;
    d->fb_len = f.smem_len;
    void *mem = mmap(NULL, d->fb_len ? d->fb_len : 4096, PROT_READ | PROT_WRITE,
                     MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        GZ_ERROR("display: mmap %s: %s", d->fb_path, strerror(errno));
        close(fd);
        d->fb_fd = -1;
        return -1;
    }
    d->fb_mem = mem;
    GZ_INFO("display: framebuffer %s %dx%d %dbpp", d->fb_path, d->fb_w, d->fb_h, d->fb_bpp);
    return 0;
}

void gz_display_close(gz_display *d) {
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
    return d->hdmi_connected ? "HDMI podłączony" : "Tylko panel";
}
