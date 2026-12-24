/* GameHub Zero — minimalny JSON (parse + build + stringify).
 * Wystarczający dla config.json, keymap, deskryptorów backendów i eksportu biblioteki. */
#ifndef GZ_JSON_H
#define GZ_JSON_H

#include <stddef.h>

typedef enum {
    GZ_JSON_NULL = 0,
    GZ_JSON_BOOL,
    GZ_JSON_NUM,
    GZ_JSON_STR,
    GZ_JSON_ARR,
    GZ_JSON_OBJ
} gz_json_type;

typedef struct gz_json gz_json;
struct gz_json {
    gz_json_type type;
    int    bval;
    double num;
    char  *str;        /* GZ_JSON_STR: własny */
    char **keys;       /* GZ_JSON_OBJ */
    gz_json **items;   /* GZ_JSON_OBJ: wartości; GZ_JSON_ARR: elementy */
    size_t len, cap;
};

/* Parser. Zwraca NULL przy błędzie; errbuf (opcjonalnie) opis błędu. */
gz_json *gz_json_parse(const char *text, size_t len,
                       char *errbuf, size_t errsz);
void     gz_json_free(gz_json *j);

/* Konstruktory (własność przechodzi do rodzica przez set/push) */
gz_json *gz_json_new_null(void);
gz_json *gz_json_new_bool(int b);
gz_json *gz_json_new_num(double n);
gz_json *gz_json_new_str(const char *s);
gz_json *gz_json_new_obj(void);
gz_json *gz_json_new_arr(void);

void gz_json_obj_set(gz_json *obj, const char *key, gz_json *val); /* przejmuje val */
void gz_json_arr_push(gz_json *arr, gz_json *val);                 /* przejmuje val */

/* Dostęp */
gz_json *gz_json_get(const gz_json *j, const char *key);   /* tylko OBJ */
gz_json *gz_json_at(const gz_json *j, size_t i);            /* ARR/OBJ wartosc */
size_t   gz_json_len(const gz_json *j);
const char *gz_json_key_at(const gz_json *j, size_t i);     /* OBJ */

const char *gz_json_str(const gz_json *j, const char *def);
double      gz_json_num(const gz_json *j, double def);
int         gz_json_int(const gz_json *j, int def);
int         gz_json_bool(const gz_json *j, int def);

/* Serializacja; wynik zwalnia caller. pretty=1 — wcięcia 2 spacje. */
char *gz_json_stringify(const gz_json *j, int pretty);

#endif
