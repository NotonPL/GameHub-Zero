/* GameHub Zero — warstwa języków (EN domyślnie, PL opcjonalnie). */
#include "gz_i18n.h"

#include <stdio.h>
#include <string.h>

static char g_lang[8] = "en";

void gz_i18n_set(const char *lang) {
    if (lang && !strcmp(lang, "pl")) snprintf(g_lang, sizeof g_lang, "pl");
    else snprintf(g_lang, sizeof g_lang, "en");
}

const char *gz_i18n_lang(void) {
    return g_lang;
}

const char *gz_tr(const char *en, const char *pl) {
    if (!strcmp(g_lang, "pl") && pl) return pl;
    return en ? en : "";
}

void gz_i18n_games(char *out, size_t outsz, size_t n) {
    if (!out || !outsz) return;
    if (!strcmp(g_lang, "pl")) {
        /* polska odmiana: 1 gra, 2-4 gry (poza 12-14), reszta gier */
        if (n == 1) snprintf(out, outsz, "%zu gra", n);
        else if (n % 10 >= 2 && n % 10 <= 4 &&
                 !(n % 100 >= 12 && n % 100 <= 14))
            snprintf(out, outsz, "%zu gry", n);
        else
            snprintf(out, outsz, "%zu gier", n);
    } else {
        snprintf(out, outsz, "%zu game%s", n, n == 1 ? "" : "s");
    }
}
