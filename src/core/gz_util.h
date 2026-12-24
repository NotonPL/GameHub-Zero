/* GameHub Zero — utilitarne funkcje: bufor, listy stringów, pliki. */
#ifndef GZ_UTIL_H
#define GZ_UTIL_H

#include <stddef.h>
#include <stdarg.h>
#include <stdbool.h>

/* ---- dynamiczny bufor znaków ---- */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} gz_buf;

void  gz_buf_init(gz_buf *b);
void  gz_buf_free(gz_buf *b);
void  gz_buf_clear(gz_buf *b);
void  gz_buf_append(gz_buf *b, const char *s, size_t n);
void  gz_buf_puts(gz_buf *b, const char *s);
void  gz_buf_printf(gz_buf *b, const char *fmt, ...);
char *gz_buf_detach(gz_buf *b);      /* przejmuje własność, zeruje bufor */

/* ---- lista stringów (kopiująca) ---- */
typedef struct {
    char **items;
    size_t len;
    size_t cap;
} gz_strlist;

void gz_strlist_init(gz_strlist *l);
void gz_strlist_free(gz_strlist *l);
void gz_strlist_push(gz_strlist *l, const char *s);      /* kopia */
void gz_strlist_pushf(gz_strlist *l, const char *fmt, ...);
void gz_strlist_push_owned(gz_strlist *l, char *s);      /* przejmuje */

/* ---- pamiec / stringi ---- */
void *gz_xmalloc(size_t n);
void *gz_xcalloc(size_t n, size_t sz);
void *gz_xrealloc(void *p, size_t n);
char *gz_strdup(const char *s);
char *gz_strndup(const char *s, size_t n);

/* ---- pliki ---- */
int    gz_read_file(const char *path, char **out, size_t *out_len);  /* 0=ok */
int    gz_write_file(const char *path, const char *data, size_t len);
int    gz_mkdirs(const char *path, int mode);                        /* 0=ok */
bool   gz_file_exists(const char *path);
bool   gz_is_dir(const char *path);
/* Uruchomienie procesu bez powłoki: fork + execvp + wait, stdio → /dev/null.
 * Zwraca 0, gdy proces zakończył się kodem 0. */
int    gz_run_argv(char *const argv[]);

/* ---- stringi ---- */
bool   gz_starts_with(const char *s, const char *prefix);
bool   gz_ends_with(const char *s, const char *suffix);
bool   gz_ends_with_ci(const char *s, const char *suffix);
void   gz_to_lower(char *s);
char  *gz_trim(char *s);              /* in-place, zwraca s */
int    gz_strcasecmp(const char *a, const char *b);
/* nazwa pliku bez katalogu i bez rozszerzenia (zapisuje do out, zwraca out) */
char  *gz_basename_noext(const char *path, char *out, size_t outsz);

/* FNV-1a */
unsigned long gz_hash(const char *s);

/* ---- formaty plików gier ---- */
bool gz_is_pe(const char *path);      /* Windows: MZ + nagłówek PE */
bool gz_is_dos_mz(const char *path);  /* DOS: MZ bez nagłówka PE */
/* ELF: true gdy magia poprawna; machine (opcjonalnie) = e_machine
 * (0xB7 = AArch64, 0x3E = x86-64). */
bool gz_is_elf(const char *path, unsigned short *machine);

/* Launcher gry w katalogu (poziom top — bez schodzenia w podkatalogi):
 * DOS: exe (MZ bez PE) / com / bat, pomija instalatory (setup/unins/…);
 *   zwraca ścieżkę względną (z '/'), 0 = OK.
 * Linux: plik o nazwie katalogu (ELF) albo <nazwa>.sh. */
int  gz_dos_launcher(const char *dir, char *out, size_t outsz);
int  gz_linux_launcher(const char *dir, char *out, size_t outsz);

#endif
