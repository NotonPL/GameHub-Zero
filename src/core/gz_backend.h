/* GameHub Zero — Emulator Manager: rejestr backendów, detekcja, budowanie argv. */
#ifndef GZ_BACKEND_H
#define GZ_BACKEND_H

#include "gz_scanner.h"
#include "gz_config.h"
#include "gz_util.h"

typedef struct gz_backend {
    const char  *id;           /* "retroarch" | "dosbox" | "scummvm" | "linux" */
    const char  *name;
    const char **platforms;    /* NULL-terminated */
    const char  *exe;          /* główna nazwa binarki w PATH */
    const char  *exe_alt[8];   /* alternatywy (absolutne ścieżki / warianty nazwy) */
    const char  *apt_pkg;      /* pakiet apt do komunikatu „brak emulatora"
                                * (NIE nazwa binarki: x64sc→vice, fuse→fuse-emulator) */
    const char **required_bios;
    const char  *notes;
    /* wynik detekcji (uzupełnia gz_backend_probe_all) */
    int  available;
    char resolved[512];
    char version[64];
    /* dla backendów z JSON (użytkownik): */
    int   custom;
    char **argv_tmpl;          /* np. {"-L","{core}","{rom}"} */
    char **platforms_owned;
} gz_backend;

/* Rejestr: wpisy wbudowane + wczytane z JSON (te same wskaźniki co by_id). */
size_t      gz_backend_count(void);
gz_backend *gz_backend_at(size_t i);
gz_backend *gz_backend_by_id(const char *id);

/* Czy ten backend jest wbudowanym RetroArch wymagającym rdzenia libretro?
 * Custom JSON o id "retroarch" może mieć własny argv i nie potrzebuje -L. */
int gz_backend_requires_core(const gz_backend *b);

/* Detekcja: PATH + warianty + krótki probe wersji. */
int gz_backend_probe_all(void);

/* jw., z configem: `backends.exe.<id>` (np. backends.exe.scummvm) wymusza
 * własną ścieżkę binarki — wygrywa nad PATH/wariantami (snap, flatpak,
 * instalacja lokalna użytkownika). cfg może być NULL. */
int gz_backend_probe_all_cfg(const gz_config *cfg);

/* Ścieżki do przeglądania/edycji configu emulatora (zakładka Emulators):
 * config_dir  — katalog konfiguracji/tworzony ~/Games/Config/<id>;
 *                gdy backend znaleziony, preferowany jest katalog jego
 *                binarki (plik binarny użytkownik chce widzieć w browserze).
 * config_file — główny plik configu (retroarch: append.cfg, scummvm:
 *                scummvm.ini z ~/.config, dosbox: pierwszy *.conf gry),
 * tworzony jako pusty gdy brak — zawsze istnieje po wywołaniu. */
int gz_backend_config_dir(const gz_backend *b, char *out, size_t outsz);
int gz_backend_config_file(const gz_backend *b, char *out, size_t outsz);

/* Wybór backendu: ręczny wybór (backend_override) > config default per platforma > NULL. */
int gz_dos_launchable(const char *path);   /* plik MZ / katalog z launcherem DOS */
const char *gz_backend_pick(const char *platform, const char *backend_override,
                            const gz_config *cfg);

/* Buduje argv dla gry (wywołuje wewnętrzny build per backend). 0 = sukces. */
int gz_backend_build_argv(const gz_backend *b, const char *game_path,
                          const char *platform, const char *game_name,
                          const gz_config *cfg, gz_strlist *argv);

/* Dodatkowe deskryptory JSON z katalogu (override użytkownika).
 * { "id","name","platforms":[...],"exe","argv":["…{rom}…","…"], "bios":[...] } */
int gz_backend_load_dir(const char *dir);

/* Mapowanie platforma → rdzeń libretro (config "backends.cores"). */
const char *gz_core_for_platform(const gz_config *cfg, const char *platform);

/* Rekomendowany (nie wymagany) BIOS dla platformy — tekst dla UI albo NULL. */
const char *gz_recommended_bios(const char *platform);

/* Katalog rdzeni libretro (szukany w znanych miejscach). */
const char *gz_core_dir(void);
/* Szuka <core>.so we wszystkich katalogach (env, config, system,
 * gamehub-zero-cores). Zwraca1 i wpisuje pełną ścieżkę do out. */
int gz_core_find(const char *core, char *out, size_t outsz);

/* Diagnostyka do --check: status backendów, rdzeni i BIOS. Wypisuje tekst
 * do `out`, zwraca liczbę platform bez gotowego emulatora (0 = komplet). */
int gz_backend_check(const gz_config *cfg, char *out, size_t outsz);

#endif
