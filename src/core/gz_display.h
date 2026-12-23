/* GameHub Zero — Display Manager: DRM/KMS detect, hot-plug, framebuffer (prompt §6). */
#ifndef GZ_DISPLAY_H
#define GZ_DISPLAY_H

#include <stddef.h>
#include <stdint.h>

#define GZ_MAX_CONNECTORS 8
#define GZ_MAX_MODES 12

typedef struct {
    char sysfs[256];                     /* korzeń sysfs (mock w testach: GZ_SYSFS_ROOT) */
    int  hdmi_connected;                 /* 1 = zewnętrzny monitor podłączony */
    char connectors[GZ_MAX_CONNECTORS][128];
    int  nconn;
    int  uevent_fd;                      /* netlink kobject-uevent, -1 = brak */
    int  uevent_ok;

    /* panel framebuffer (ew. bufor symulowany gdy brak fbdev) */
    int  fb_fd;
    int  fb_w, fb_h, fb_bpp;             /* bpp 16 lub 32 */
    unsigned char *fb_mem;
    size_t fb_len;
    int  is_sim;                         /* 1 = brak /dev/fb* → własny bufor 320x170 */
    uint16_t *sim_fb;
    char fb_path[128];

    /* preferowany wyjście (auto|panel|hdmi) + eski FB + tryby DRM */
    char prefer[16];                   /* ustawiane z configa display.mode */
    int  on_external;                  /*1 = rysujemy na fb zewnętrznych (HDMI) */
    char modes[GZ_MAX_MODES][16];      /* "1920x1080", … z sysfs connectora */
    int  nmodes;
} gz_display;

/* Inicjalizacja: sysfs_root=NULL → env GZ_SYSFS_ROOT lub /sys. */
int  gz_display_init(gz_display *d, const char *sysfs_root);
/* Zalej framebuffer czernią (bez symulacji) — przed zamknięciem, żeby TV
 * nie pokazywała ostatniego kadru launchera po wyjściu. */
void gz_display_blank(gz_display *d);
/* Skan connectorów; zwraca 1 gdy stan się zmienił. */
int  gz_display_scan(gz_display *d);
/* Otwiera netlink uevent (niekrytyczne — awaria = okresowy skan). */
int  gz_display_open_uevent(gz_display *d);
/* Czeka timeout_ms na uevent; po zdarzeniu reskan. 1 = zmiana stanu. */
int  gz_display_wait(gz_display *d, int timeout_ms);

/* Panel: otwiera framebuffer ($LV_LINUX_FBDEV_DEVICE → /dev/fb_lcd);
 * brak → bufor symulowany 320×170 (desktop/testy). */
int  gz_display_open_fb(gz_display *d);
void gz_display_close(gz_display *d);

/* Bufor renderowania launchera (RGB565) + wymiary. */
uint16_t *gz_display_pixels(gz_display *d);
int       gz_display_w(const gz_display *d);
int       gz_display_h(const gz_display *d);
/* Skopiuj bufor do framebuffera (konwersja 565→888 przy bpp=32). */
void      gz_display_flip(gz_display *d);

/* Nazwa polityki: ask|keep|relaunch (z configa) — helper dla UI. */
const char *gz_display_state_name(const gz_display *d);

/* Preferencja wyjścia: auto|panel|hdmi (po zmianie warto zamknąć i
 * otworzyć fb ponownie — gz_display_reopen_fb). */
void gz_display_set_prefer(gz_display *d, const char *mode);
/* Czyta listę trybów (WxH) z sysfs podłączonego connectora. Zwraca n. */
int  gz_display_refresh_modes(gz_display *d);
/* "auto" = bez zmian; "WxH" = FBIOPUT_VSCREENINFO (best-effort; -1 = odmowa). */
int  gz_display_apply_resolution(gz_display *d, const char *res);
/* Hotplug: zamknij bieżący fb i otwórz ponownie wg prefer+stanu HDMI. */
int  gz_display_reopen_fb(gz_display *d);
/* Presentacja: skopiuj/skaluj canvas na fb (nearest) z ramką wokół
 * obrazu, gdy wymiary się różnią (pełny ekran + ramka). */
void gz_display_present(gz_display *d, const uint16_t *src, int sw, int sh);

#endif
