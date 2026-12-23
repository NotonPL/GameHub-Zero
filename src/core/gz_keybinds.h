/* GameHub Zero — keybindy per gra: dowolny klawisz → dowolny przycisk RetroPad.
 * Nadpisania trzymamy w ~/Games/Config/keybinds.json (gra → {btn: klawisz RA}),
 * a gen_retroarch_cfg dopisuje je do append.cfg jako input_player1_*. */
#ifndef GZ_KEYBINDS_H
#define GZ_KEYBINDS_H

#include <stddef.h>

/* Przyciski RetroPad w kolejności UI (NULL-terminated). */
extern const char *const GZ_KB_BUTTONS[];

/* Domyślny klawisz RetroArch dla przycisku (do wyświetlenia, gdy brak nadpisania). */
const char *gz_keybinds_default(const char *btn);

/* Odczyt nadpisania dla gry. Zwraca0 gdy jest (out = nazwa RA, np. "f"). */
int gz_keybinds_get(const char *game_path, const char *btn, char *out, size_t n);
/* Zapis nadpisania; ra_key=NULL → usuń (powrót do domyślnego). */
int gz_keybinds_set(const char *game_path, const char *btn, const char *ra_key);

/* evdev KEY_* → nazwa RetroArch ("f","left","space",…); NULL = nieobsługiwany. */
const char *gz_ra_key_name(int keycode);

#endif
