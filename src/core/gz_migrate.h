/* GameHub Zero — migracja biblioteki do struktury per-gra (Fala 3):
 * plik gry → katalog gry (NES/A.nes → NES/A/A.nes) + podkatalogi
 * saves/states/config. Zawsze najpierw kopia zapasowa (tar), potem
 * ruch, potem manifest (Backups/manifest-<ts>.json) do ewentualnego
 * cofnięcia. */
#ifndef GZ_MIGRATE_H
#define GZ_MIGRATE_H

#include <stddef.h>

typedef struct {
    int moved;        /* przeniesione pliki gier */
    int dirs_made;    /* utworzone katalogi danych (saves/states/config) */
    int skipped;      /* pominięte (już uporządkowane / kolizja) */
    int backup_ok;    /* 1 = kopia tar OK lub nie było czego kopiować */
    char backup[600]; /* ścieżka kopii tar.gz (pusta, gdy nie było czego) */
    char manifest[600];
} gz_migrate_result;

/* Backup → przeniesienie → manifest. 0 = sukces; -1 = błąd (nic bez
 * kopii nie jest przenoszone). Bezpieczne przy powtórnym wywołaniu
 * (idempotentne: już uporządkowane gry pomijane). */
int gz_migrate_organize(gz_migrate_result *out);

#endif
