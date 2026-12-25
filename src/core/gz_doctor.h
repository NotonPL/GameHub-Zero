/* GameHub Zero — --doctor: pełna diagnostyka instalacji.
 * Odpowiada na pytania: gdzie launcher szuka gier, co widzi na dysku,
 * co jest w bazie, czy skan działa, jaki jest stan sieci i zegara.
 * Uruchamiane świadomie przez użytkownika (sudo niepotrzebne, ale działa). */
#ifndef GZ_DOCTOR_H
#define GZ_DOCTOR_H

#ifdef __cplusplus
extern "C" {
#endif

/* Wypisuje raport diagnostyczny na stdout. Zwraca 0 = wszystko wygląda OK,
 * 1 = znaleziono problemy (wypisane w raporcie). */
int gz_doctor_run(void);

#ifdef __cplusplus
}
#endif
#endif /* GZ_DOCTOR_H */
