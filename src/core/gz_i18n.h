/* GameHub Zero — warstwa języków (EN domyślnie, PL opcjonalnie). */
#ifndef GZ_I18N_H
#define GZ_I18N_H

#include <stddef.h>

/* Ustawia język: "en" (domyślnie) lub "pl". NULL/inne = "en". */
void gz_i18n_set(const char *lang);
const char *gz_i18n_lang(void);

/* Zwraca `en` gdy język to angielski, `pl` gdy polski. */
const char *gz_tr(const char *en, const char *pl);

/* Poprawna odmiana liczby gier: "1 game"/"32 games", "1 gra"/"5 gier". */
void gz_i18n_games(char *out, size_t outsz, size_t n);

#define T(en, pl) gz_tr(en, pl)

#endif
