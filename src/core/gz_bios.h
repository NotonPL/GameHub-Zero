/* GameHub Zero — wykrywanie BIOS (prompt §5: bez pobierania chronionych plików). */
#ifndef GZ_BIOS_H
#define GZ_BIOS_H

typedef struct {
    char name[128];        /* plik */
    char for_platform[32]; /* "" = ogólny */
    int  present;
    long long size;
    int  required;         /* 1 = bez tego część gier nie startuje */
} gz_bios_entry;

/* Skanuje katalog BIOS i listę znanych plików dla `platform` (NULL = wszystkie). */
int gz_bios_scan(const char *bios_dir, const char *platform,
                 gz_bios_entry *out, int max, int *count);

/* Czy plik istnieje w katalogu BIOS (dowolna wielkość). */
int gz_bios_have(const char *bios_dir, const char *fname);

#endif
