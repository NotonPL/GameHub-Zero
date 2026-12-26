#include "gz_library.h"
#include "gz_util.h"
#include "gz_log.h"

#include "sqlite3.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

struct gz_library {
    sqlite3 *db;
};

static const char *SCHEMA =
    "CREATE TABLE IF NOT EXISTS games ("
    "  id INTEGER PRIMARY KEY,"
    "  path TEXT UNIQUE NOT NULL,"
    "  name TEXT NOT NULL,"
    "  platform TEXT NOT NULL DEFAULT 'unknown',"
    "  backend TEXT,"
    "  favorite INTEGER NOT NULL DEFAULT 0,"
    "  play_count INTEGER NOT NULL DEFAULT 0,"
    "  last_played INTEGER NOT NULL DEFAULT 0,"
    "  compat TEXT NOT NULL DEFAULT 'unknown',"
    "  notes TEXT NOT NULL DEFAULT '',"
    "  missing INTEGER NOT NULL DEFAULT 0,"
    "  platform_manual INTEGER NOT NULL DEFAULT 0"
    ");"
    "CREATE TABLE IF NOT EXISTS meta ("
    "  key TEXT PRIMARY KEY, value TEXT"
    ");"
    "CREATE INDEX IF NOT EXISTS idx_games_platform ON games(platform);"
    "CREATE INDEX IF NOT EXISTS idx_games_recent ON games(last_played DESC);";

static int exec_sql(sqlite3 *db, const char *sql) {
    char *err = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        GZ_ERROR("sqlite: %s", err ? err : "?");
        sqlite3_free(err);
    }
    return rc == SQLITE_OK ? 0 : -1;
}

/* CREATE TABLE IF NOT EXISTS does not migrate an existing library.  Add the
 * manual-classification flag once, without touching games or user metadata. */
static int ensure_platform_manual_column(sqlite3 *db) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(games)", -1, &st, NULL) != SQLITE_OK)
        return -1;
    int found = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char *name = sqlite3_column_text(st, 1);
        if (name && !strcmp((const char *)name, "platform_manual")) {
            found = 1;
            break;
        }
    }
    sqlite3_finalize(st);
    if (found) return 0;
    return exec_sql(db, "ALTER TABLE games ADD COLUMN platform_manual "
                        "INTEGER NOT NULL DEFAULT 0");
}

gz_library *gz_library_open(const char *db_path) {
    sqlite3 *db = NULL;
    if (sqlite3_open(db_path, &db) != SQLITE_OK) {
        GZ_ERROR("library: nie można otworzyć %s: %s", db_path, sqlite3_errmsg(db));
        if (db) sqlite3_close(db);
        return NULL;
    }
    sqlite3_busy_timeout(db, 2000);
    if (exec_sql(db, SCHEMA) != 0 || ensure_platform_manual_column(db) != 0) {
        sqlite3_close(db);
        return NULL;
    }
    gz_library *lib = gz_xcalloc(1, sizeof *lib);
    lib->db = db;
    return lib;
}

void gz_library_close(gz_library *lib) {
    if (!lib) return;
    if (lib->db) sqlite3_close(lib->db);
    free(lib);
}

static void set_meta(sqlite3 *db, const char *key, const char *val) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "INSERT INTO meta(key,value) VALUES(?,?) "
                               "ON CONFLICT(key) DO UPDATE SET value=excluded.value",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, val, -1, SQLITE_TRANSIENT);
        sqlite3_step(st);
    }
    sqlite3_finalize(st);
}

static char *get_meta(sqlite3 *db, const char *key) {
    sqlite3_stmt *st = NULL;
    char *out = NULL;
    if (sqlite3_prepare_v2(db, "SELECT value FROM meta WHERE key=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW)
            out = gz_strdup((const char *)sqlite3_column_text(st, 0));
    }
    sqlite3_finalize(st);
    return out;
}

int gz_library_sync(gz_library *lib, const gz_scan_list *scan) {
    if (!lib || !scan) return -1;
    exec_sql(lib->db, "BEGIN");
    sqlite3_stmt *up = NULL, *miss = NULL, *mv = NULL, *dup = NULL, *ex = NULL;
    sqlite3_prepare_v2(lib->db,
        "INSERT INTO games(path,name,platform,missing) VALUES(?,?,?,0) "
        "ON CONFLICT(path) DO UPDATE SET name=excluded.name, "
        "platform=CASE WHEN games.platform_manual=1 THEN games.platform "
        "ELSE excluded.platform END, missing=0",
        -1, &up, NULL);
    sqlite3_prepare_v2(lib->db, "UPDATE games SET missing=1", -1, &miss, NULL);
    sqlite3_prepare_v2(lib->db, "SELECT 1 FROM games WHERE path=?", -1, &ex, NULL);
    /* FAZA 2 — adopcja: przeniesienie gry (ta sama nazwa, inna ścieżka):
     * stary wpis [missing] PODĄŻA za plikiem (z ulubionymi/notatkami).
     * Najpierw wiersz o tej samej platformie, potem ANY o tej samej
     * nazwie — przy zmianie detekcji (dos↔win) przeniesiony plik nie
     * zostaje duplikatem [missing] obok nowego wpisu. */
    sqlite3_prepare_v2(lib->db,
        "UPDATE games SET path=?1, "
        "platform=CASE WHEN platform_manual=1 THEN platform ELSE ?3 END, missing=0 "
        "WHERE rowid=(SELECT rowid FROM games WHERE missing=1 AND name=?2 "
        "  AND path<>?1 ORDER BY (platform=?3) DESC LIMIT 1) "
        "  AND NOT EXISTS(SELECT 1 FROM games WHERE path=?1)",
        -1, &mv, NULL);
    /* FAZA 3 — duplikaty: ta sama nazwa, inna ścieżka — BEZ warunku
     * platformy; uruchamiana PO adopcji wszystkich pozycji skanu
     * (wcześniej leciała w pętli PRZED adopcją innego pliku o tej samej
     * nazwie → przeniesiona gra traciła ulubione/postępy, a przy dwóch
     * różnych grach o identycznej nazwie kasowała wiersz niewłaściwej). */
    sqlite3_prepare_v2(lib->db,
        "DELETE FROM games WHERE missing=1 AND name=?2 AND path<>?1",
        -1, &dup, NULL);

    /* FAZA 1: wszystko, czego nie ma w skanie, staje się [missing] */
    if (miss) { sqlite3_step(miss); sqlite3_finalize(miss); }

    int n = 0;
    /* FAZA 2: upsert po ścieżce; nowa ścieżka → najpierw adopcja [missing]
     * wiersza o tej samej nazwie (zachowuje ulubione/play_count/notatki) */
    for (size_t i = 0; i < scan->len; i++) {
        const gz_scan_item *it = &scan->items[i];
        if (!up) break;
        int exists = 0;
        if (ex) {
            sqlite3_bind_text(ex, 1, it->path, -1, SQLITE_TRANSIENT);
            exists = (sqlite3_step(ex) == SQLITE_ROW);
            sqlite3_reset(ex);
            sqlite3_clear_bindings(ex);
        }
        if (!exists && mv) {
            sqlite3_bind_text(mv, 1, it->path, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(mv, 2, it->name, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(mv, 3, it->platform, -1, SQLITE_TRANSIENT);
            sqlite3_step(mv);
            sqlite3_reset(mv);
            sqlite3_clear_bindings(mv);
        }
        sqlite3_bind_text(up, 1, it->path, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(up, 2, it->name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(up, 3, it->platform, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(up) == SQLITE_DONE) n++;
        sqlite3_reset(up);
        sqlite3_clear_bindings(up);
    }
    /* FAZA 3: usuń POZOSTAŁE [missing] wiersze o nazwach obecnych w skanie
     * (duplikaty po przeniesieniu/zmianie nazwy). Brakujące gry o nazwach,
     * których w skanie NIE ma, zostają jako [missing] — to ich „grób". */
    for (size_t i = 0; i < scan->len; i++) {
        const gz_scan_item *it = &scan->items[i];
        if (!dup) break;
        sqlite3_bind_text(dup, 1, it->path, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(dup, 2, it->name, -1, SQLITE_TRANSIENT);
        sqlite3_step(dup);
        sqlite3_reset(dup);
        sqlite3_clear_bindings(dup);
    }
    sqlite3_finalize(up);
    if (mv) sqlite3_finalize(mv);
    if (dup) sqlite3_finalize(dup);
    if (ex) sqlite3_finalize(ex);
    char ts[32];
    snprintf(ts, sizeof ts, "%lld", (long long)time(NULL));
    set_meta(lib->db, "last_scan", ts);
    int rc = exec_sql(lib->db, "COMMIT");
    GZ_INFO("library: zsynchronizowano %d wpisów", n);
    return rc;
}

static void row_to_game(sqlite3_stmt *st, gz_game *g) {
    memset(g, 0, sizeof *g);
    g->id = sqlite3_column_int64(st, 0);
    const unsigned char *p;
    g->path = gz_strdup((p = sqlite3_column_text(st, 1)) ? (const char *)p : "");
    g->name = gz_strdup((p = sqlite3_column_text(st, 2)) ? (const char *)p : "");
    g->platform = gz_strdup((p = sqlite3_column_text(st, 3)) ? (const char *)p : "unknown");
    g->backend = (p = sqlite3_column_text(st, 4)) ? gz_strdup((const char *)p) : NULL;
    g->favorite = sqlite3_column_int(st, 5);
    g->play_count = sqlite3_column_int(st, 6);
    g->last_played = sqlite3_column_int64(st, 7);
    g->compat = gz_strdup((p = sqlite3_column_text(st, 8)) ? (const char *)p : "unknown");
    g->notes = gz_strdup((p = sqlite3_column_text(st, 9)) ? (const char *)p : "");
    g->missing = sqlite3_column_int(st, 10);
}

static const char *QUERY_COLS =
    "SELECT id,path,name,platform,backend,favorite,play_count,last_played,"
    "compat,notes,missing FROM games ";

int gz_library_query(gz_library *lib, const char *platform,
                     int favorites_only, int recent_only, gz_game_list *out) {
    memset(out, 0, sizeof *out);
    if (!lib) return -1;

    gz_buf sql;
    gz_buf_init(&sql);
    gz_buf_puts(&sql, QUERY_COLS);
    gz_buf_puts(&sql, "WHERE 1=1");
    if (platform && *platform && strcmp(platform, "all") != 0)
        gz_buf_printf(&sql, " AND platform='%s'", platform); /* id z listy zamkniętej */
    if (favorites_only) gz_buf_puts(&sql, " AND favorite=1");
    if (recent_only) gz_buf_puts(&sql, " AND last_played>0");
    gz_buf_puts(&sql, recent_only ? " ORDER BY last_played DESC" : " ORDER BY name COLLATE NOCASE");

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(lib->db, sql.data, -1, &st, NULL) != SQLITE_OK) {
        GZ_ERROR("library query: %s", sqlite3_errmsg(lib->db));
        gz_buf_free(&sql);
        return -1;
    }
    gz_buf_free(&sql);

    size_t cap = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (out->len == cap) {
            cap = cap ? cap * 2 : 64;
            out->items = gz_xrealloc(out->items, cap * sizeof(gz_game));
        }
        row_to_game(st, &out->items[out->len++]);
    }
    sqlite3_finalize(st);
    return 0;
}

void gz_game_list_free(gz_game_list *l) {
    for (size_t i = 0; i < l->len; i++) {
        free(l->items[i].path);
        free(l->items[i].name);
        free(l->items[i].platform);
        free(l->items[i].backend);
        free(l->items[i].compat);
        free(l->items[i].notes);
    }
    free(l->items);
    memset(l, 0, sizeof *l);
}

static int run_id_update(gz_library *lib, const char *sql, long id, const char *b1, int i1) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(lib->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, id);
    if (b1) sqlite3_bind_text(st, 2, b1, -1, SQLITE_TRANSIENT);
    if (i1 >= 0) sqlite3_bind_int(st, 2, i1);
    int rc = sqlite3_step(st) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(st);
    return rc;
}

int gz_library_record_play(gz_library *lib, long id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(lib->db,
            "UPDATE games SET play_count=play_count+1, last_played=? WHERE id=?",
            -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, (long long)time(NULL));
    sqlite3_bind_int64(st, 2, id);
    int rc = sqlite3_step(st) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(st);
    return rc;
}

int gz_library_set_favorite(gz_library *lib, long id, int fav) {
    return run_id_update(lib, "UPDATE games SET favorite=?2 WHERE id=?1", id, NULL, fav);
}

int gz_library_assign(gz_library *lib, long id, const char *platform, const char *backend) {
    sqlite3_stmt *st = NULL;
    const char *sql = platform
        ? "UPDATE games SET platform=?2, platform_manual=1, backend=?3 WHERE id=?1"
        : "UPDATE games SET backend=?3 WHERE id=?1";
    if (sqlite3_prepare_v2(lib->db, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, id);
    if (platform) sqlite3_bind_text(st, 2, platform, -1, SQLITE_TRANSIENT);
    if (backend) sqlite3_bind_text(st, 3, backend, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(st, 3);
    int rc = sqlite3_step(st) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(st);
    return rc;
}

int gz_library_rename(gz_library *lib, long id, const char *name) {
    return run_id_update(lib, "UPDATE games SET name=?2 WHERE id=?1", id, name, -1);
}

int gz_library_delete_missing(gz_library *lib) {
    return exec_sql(lib->db, "DELETE FROM games WHERE missing=1");
}

int gz_library_delete_id(gz_library *lib, long id) {
    if (!lib) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(lib->db, "DELETE FROM games WHERE id=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, id);
    int rc = sqlite3_step(st) == SQLITE_DONE ? 0 : -1;
    sqlite3_finalize(st);
    if (rc == 0) GZ_INFO("library: usunięto wpis id=%ld", id);
    return rc;
}

int gz_library_stats(gz_library *lib, gz_lib_stats *out) {
    memset(out, 0, sizeof *out);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(lib->db,
            "SELECT COUNT(*), SUM(favorite), SUM(missing) FROM games", -1, &st, NULL) != SQLITE_OK)
        return -1;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out->total = sqlite3_column_int(st, 0);
        out->favorites = sqlite3_column_int(st, 1);
        out->missing = sqlite3_column_int(st, 2);
    }
    sqlite3_finalize(st);
    char *ls = get_meta(lib->db, "last_scan");
    if (ls) { out->last_scan = atoll(ls); free(ls); }
    return 0;
}
