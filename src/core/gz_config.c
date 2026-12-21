#include "gz_config.h"
#include "gz_util.h"
#include "gz_log.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

gz_json *gz_config_defaults(void) {
    gz_json *r = gz_json_new_obj();
    gz_json_obj_set(r, "schema", gz_json_new_num(1));
    gz_json_obj_set(r, "scan_on_start", gz_json_new_bool(1));

    gz_json *disp = gz_json_new_obj();
    gz_json_obj_set(disp, "mode", gz_json_new_str("auto"));            /* auto|panel|hdmi */
    gz_json_obj_set(disp, "hdmi_loss_policy", gz_json_new_str("ask")); /* ask|keep|relaunch */
    gz_json_obj_set(disp, "aspect", gz_json_new_str("correct"));       /* correct|stretch */
    gz_json_obj_set(disp, "scale", gz_json_new_str("integer"));        /* integer|fit */
    gz_json_obj_set(r, "display", disp);

    gz_json *perf = gz_json_new_obj();
    gz_json_obj_set(perf, "fps_limit", gz_json_new_num(0));   /* 0 = bez limitu */
    gz_json_obj_set(perf, "vsync", gz_json_new_bool(0));
    gz_json_obj_set(perf, "audio_buffer", gz_json_new_num(1024));
    gz_json_obj_set(perf, "show_stats", gz_json_new_bool(1));
    gz_json_obj_set(r, "performance", perf);

    /* domyślne backendy i rdzenie per platforma */
    gz_json *defs = gz_json_new_obj();
    gz_json_obj_set(defs, "nes", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "snes", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gb", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gbc", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gba", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "sms", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gg", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "md", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "ps1", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "dos", gz_json_new_str("dosbox"));
    gz_json_obj_set(defs, "scummvm", gz_json_new_str("scummvm"));
    gz_json_obj_set(defs, "linux", gz_json_new_str("linux"));

    gz_json *cores = gz_json_new_obj();
    gz_json_obj_set(cores, "nes", gz_json_new_str("nestopia_libretro"));
    gz_json_obj_set(cores, "snes", gz_json_new_str("snes9x_libretro"));
    gz_json_obj_set(cores, "gb", gz_json_new_str("gambatte_libretro"));
    gz_json_obj_set(cores, "gbc", gz_json_new_str("gambatte_libretro"));
    gz_json_obj_set(cores, "gba", gz_json_new_str("mgba_libretro"));
    gz_json_obj_set(cores, "sms", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "gg", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "md", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "ps1", gz_json_new_str("pcsx_rearmed_libretro"));

    gz_json *back = gz_json_new_obj();
    gz_json_obj_set(back, "default", defs);
    gz_json_obj_set(back, "cores", cores);
    gz_json_obj_set(r, "backends", back);

    gz_json *paths = gz_json_new_obj();
    gz_json_obj_set(paths, "bios_extra", gz_json_new_arr());
    gz_json_obj_set(r, "paths", paths);

    gz_json *ui = gz_json_new_obj();
    gz_json_obj_set(ui, "theme", gz_json_new_str("dark"));
    gz_json_obj_set(ui, "list_mode", gz_json_new_str("list"));
    gz_json_obj_set(ui, "language", gz_json_new_str("en"));
    gz_json_obj_set(r, "ui", ui);

    return r;
}

int gz_config_load(gz_config *c, const char *path) {
    memset(c, 0, sizeof *c);
    snprintf(c->path, sizeof c->path, "%s", path);
    char *text = NULL;
    if (gz_read_file(path, &text, NULL) == 0) {
        char err[256];
        gz_json *j = gz_json_parse(text, strlen(text), err, sizeof err);
        free(text);
        if (!j) {
            GZ_WARN("config: %s niepoprawny (%s) — ustawienia domyślne", path, err);
            c->root = gz_config_defaults();
            return 1; /* odzyskany */
        }
        c->root = j;
        c->loaded = 1;
        return 0;
    }
    c->root = gz_config_defaults();
    return 0;
}

int gz_config_save(gz_config *c) {
    if (!c || !c->root) return -1;
    char *text = gz_json_stringify(c->root, 1);
    int rc = gz_write_file(c->path, text, strlen(text));
    free(text);
    if (rc != 0) GZ_ERROR("config: nie udało się zapisać %s", c->path);
    return rc;
}

void gz_config_free(gz_config *c) {
    if (!c) return;
    gz_json_free(c->root);
    c->root = NULL;
}

/* "a.b.c" → wskaźnik wartości lub NULL */
static gz_json *walk(const gz_json *root, const char *key) {
    if (!root || !key) return NULL;
    const gz_json *cur = root;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ".", &save); tok; tok = strtok_r(NULL, ".", &save)) {
        if (!cur || cur->type != GZ_JSON_OBJ) return NULL;
        cur = gz_json_get(cur, tok);
    }
    return (gz_json *)cur;
}

const char *gz_config_str(const gz_config *c, const char *key, const char *def) {
    return gz_json_str(walk(c->root, key), def);
}

int gz_config_int(const gz_config *c, const char *key, int def) {
    return gz_json_int(walk(c->root, key), def);
}

/* Ustaw z tworzeniem gałęzi: "a.b" → root.a.b = val */
static gz_json *walk_create(gz_json *root, const char *key) {
    gz_json *cur = root;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *save = NULL;
    char *toks[16];
    int n = 0;
    for (char *tok = strtok_r(buf, ".", &save); tok && n < 16; tok = strtok_r(NULL, ".", &save))
        toks[n++] = tok;
    for (int i = 0; i < n; i++) {
        if (cur->type != GZ_JSON_OBJ) return NULL;
        gz_json *next = gz_json_get(cur, toks[i]);
        if (!next) {
            next = gz_json_new_obj();
            gz_json_obj_set(cur, toks[i], next);
        }
        cur = next;
    }
    return cur;
}

void gz_config_set_str(gz_config *c, const char *key, const char *val) {
    gz_json *leaf = walk_create(c->root, key);
    if (!leaf) return;
    if (leaf->type == GZ_JSON_STR) {
        free(leaf->str);
        leaf->str = gz_strdup(val);
    } else {
        /* zamień liść */
        gz_json *parent = walk_create(c->root, key); /* istnieje */
        /* prosty wariant: usunięcie i dodanie wymaga klucza rodzica — zaimplementujmy lokalnie */
        (void)parent;
        /* fallback: jeśli typ inny, nadpisz przez set na rodzicu */
        /* rozbij klucz */
        char buf[256];
        snprintf(buf, sizeof buf, "%s", key);
        char *slash = strrchr(buf, '.');
        if (slash) {
            *slash = 0;
            gz_json *p = walk_create(c->root, buf);
            if (p && p->type == GZ_JSON_OBJ)
                gz_json_obj_set(p, slash + 1, gz_json_new_str(val));
        }
    }
}

void gz_config_set_int(gz_config *c, const char *key, int val) {
    gz_json *leaf = walk_create(c->root, key);
    if (leaf && leaf->type == GZ_JSON_NUM) {
        leaf->num = val;
        return;
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *slash = strrchr(buf, '.');
    if (slash) {
        *slash = 0;
        gz_json *p = walk_create(c->root, buf);
        if (p && p->type == GZ_JSON_OBJ)
            gz_json_obj_set(p, slash + 1, gz_json_new_num(val));
    }
}
