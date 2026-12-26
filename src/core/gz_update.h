/* GameHub Zero — aktualizacja zdalna z GitHub Releases.
 * `sudo gamehub-zero --update` pobiera najnowsze stabilne wydanie (.deb)
 * i instaluje je przez dpkg. Jedyna funkcja sieciowa aplikacji —
 * uruchamiana świadomie przez użytkownika, nic nie dzieje się w tło. */
#ifndef GZ_UPDATE_H
#define GZ_UPDATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char tag[64];        /* tag_name z release, np. „v0.2.0\" */
    char ver[64];        /* wersja bez „v\", np. „0.2.0\" */
    char deb_name[192];  /* gamehub-zero_0.2.0_arm64.deb */
    char deb_url[640];
    char sums_url[640];  /* asset SHA256SUMS; pusty = brak w release */
} gz_release_info;

/* Porównanie wersji „a\" vs „b\": -1 (a<b), 0, 1 (a>b).
 * Ignoruje prefiks „v\" i niecyfrowy sufiks; segmenty numeryczne. */
int gz_update_cmp_ver(const char *a, const char *b);

/* Parsuje odpowiedź GitHub API /repos/.../releases/latest (JSON).
 * arch = „arm64\"/„amd64\" — wybiera pasujący asset .deb. 0 = sukces. */
int gz_update_parse_latest(const char *json, size_t len, const char *arch,
                           gz_release_info *out);

/* Pełny przepływ. check_only=1 → tylko sprawdź i zaraportuj (bez pobierania
 * .deb). Zwraca: 0 = jesteś aktualny, 1 = dostępna nowsza / zaktualizowano,
 * -1 = błąd (sieć, brak narzędzi, zła suma, dpkg). */
int gz_update_run(int check_only);

#ifdef __cplusplus
}
#endif
#endif /* GZ_UPDATE_H */
