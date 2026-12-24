/* GameHub Zero — Game Scanner: rozpoznawanie gier w ~/Games (prompt §5). */
#ifndef GZ_SCANNER_H
#define GZ_SCANNER_H

#include <stddef.h>

typedef struct {
    char      *path;      /* bezwzględna ścieżka pliku albo katalogu gry */
    char      *name;      /* nazwa bez rozszerzenia / katalogu */
    char      *platform;  /* "nes","snes",…,"unknown" */
    int        is_dir;    /* 1 = jednostka gry to katalog (DOS/ScummVM) */
    long long  size;     /* bajty (0 dla katalogów) */
} gz_scan_item;

typedef struct {
    gz_scan_item *items;
    size_t len, cap;
} gz_scan_list;

/* Skanuje drzewo `games_root` (recursive), klasyfikuje platformę.
 * Nie modyfikuje plików gier. Zwraca 0 przy sukcesie. */
int  gz_scan(const char *games_root, gz_scan_list *out);
void gz_scan_list_free(gz_scan_list *l);

/* Czy pierwszy segment ścieżki pod root to katalog pomijany
 * (Config/Saves/States/Screenshots/BIOS)? Używane też przez gz_watch. */
int gz_scan_skipped(const char *rel);

/* "nes" → "Nintendo Entertainment System" (dla UI); unknown → "Other" */
const char *gz_platform_display_name(const char *id);
/* Grupa sekcji UI: "Nintendo"|"Sega"|"Sony"|"DOS"|"Adventure"|"Linux"|"Other" */
const char *gz_platform_group(const char *id);

#endif
