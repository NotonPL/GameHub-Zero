/* GameHub Zero — biblioteka gier w SQLite (prompt §5: metadane lokalne). */
#ifndef GZ_LIBRARY_H
#define GZ_LIBRARY_H

#include "gz_scanner.h"
#include <stddef.h>

typedef struct {
    long       id;
    char      *path;
    char      *name;
    char      *platform;
    char      *backend;     /* ręczny wybór lub NULL */
    char      *compat;      /* ok|slow|broken|unknown */
    char      *notes;
    int        favorite;
    int        play_count;
    long long  last_played;
    int        missing;     /* plik zniknął ze skanu */
} gz_game;

typedef struct {
    gz_game *items;
    size_t   len;
} gz_game_list;

typedef struct gz_library gz_library;

gz_library *gz_library_open(const char *db_path);
void        gz_library_close(gz_library *lib);

/* Synchronizacja ze skanem: upsert + oznacz brakujące (nigdy nie usuwa). */
int gz_library_sync(gz_library *lib, const gz_scan_list *scan);

/* Filtry: platform=NULL wszystkie; favorites_only/recent_only 0/1. */
int  gz_library_query(gz_library *lib, const char *platform,
                      int favorites_only, int recent_only, gz_game_list *out);
void gz_game_list_free(gz_game_list *l);

int gz_library_record_play(gz_library *lib, long id);
int gz_library_set_favorite(gz_library *lib, long id, int fav);
int gz_library_assign(gz_library *lib, long id, const char *platform, const char *backend);
int gz_library_rename(gz_library *lib, long id, const char *name);
int gz_library_delete_missing(gz_library *lib);
int gz_library_delete_id(gz_library *lib, long id);   /* usuń wpis gry z biblioteki */

/* Statystyki do Home/System Info */
typedef struct { int total; int favorites; int missing; long long last_scan; } gz_lib_stats;
int gz_library_stats(gz_library *lib, gz_lib_stats *out);

#endif
