#include "gz_bios.h"
#include "gz_util.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

/* Znane pliki BIOS — wyłącznie wykrywanie i informacja. Nigdy nie pobieramy. */
typedef struct { const char *file; const char *platform; int required; } bios_def;

static const bios_def KNOWN[] = {
    /* PS1 — rekomendowane, nie wymagane (HLE działa) */
    { "scph5501.bin", "ps1", 0 }, { "scph5502.bin", "ps1", 0 },
    { "scph5503.bin", "ps1", 0 }, { "scph7002.bin", "ps1", 0 },
    /* Sega — opcjonalne */
    { "sms_rom.bin", "sms", 0 }, { "gg_rom.bin", "gg", 0 },
    /* NES FDS — wymagane tylko dla dyskietek FDS */
    { "disksys.rom", "nes", 0 },
    /* GBA — opcjonalny (bez niego emulacja BIOS HLE) */
    { "gba_bios.bin", "gba", 0 },
    /* PSX/PSP region — PSP poza zakresem, ale informujemy */
    { "psp_bios.bin", "psp", 0 },
    { NULL, NULL, 0 }
};

int gz_bios_have(const char *bios_dir, const char *fname) {
    if (!bios_dir || !fname) return 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", bios_dir, fname);
    return gz_file_exists(path);
}

int gz_bios_scan(const char *bios_dir, const char *platform,
                 gz_bios_entry *out, int max, int *count) {
    if (count) *count = 0;
    if (!bios_dir) return -1;
    int n = 0;
    for (int i = 0; KNOWN[i].file && n < max; i++) {
        if (platform && *platform && strcmp(KNOWN[i].platform, platform) != 0)
            continue;
        gz_bios_entry *e = &out[n++];
        memset(e, 0, sizeof *e);
        snprintf(e->name, sizeof e->name, "%s", KNOWN[i].file);
        snprintf(e->for_platform, sizeof e->for_platform, "%s", KNOWN[i].platform);
        e->required = KNOWN[i].required;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", bios_dir, KNOWN[i].file);
        struct stat st;
        if (stat(path, &st) == 0) {
            e->present = 1;
            e->size = (long long)st.st_size;
        }
    }
    if (count) *count = n;
    return 0;
}
