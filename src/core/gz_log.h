/* GameHub Zero — logowanie do ~/.local/share/gamehub-zero/logs/ (patrz prompt §12). */
#ifndef GZ_LOG_H
#define GZ_LOG_H

typedef enum {
    GZ_LOG_DEBUG = 0,
    GZ_LOG_INFO  = 1,
    GZ_LOG_WARN  = 2,
    GZ_LOG_ERROR = 3
} gz_log_level;

/* Otwiera plik logu w dir (tworzony). level: próg. echo=1 — też na stderr. */
int  gz_log_open(const char *dir, gz_log_level level, int echo);
void gz_log_close(void);
void gz_log_write(gz_log_level lvl, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#define GZ_DEBUG(...) gz_log_write(GZ_LOG_DEBUG, __VA_ARGS__)
#define GZ_INFO(...)  gz_log_write(GZ_LOG_INFO,  __VA_ARGS__)
#define GZ_WARN(...)  gz_log_write(GZ_LOG_WARN,  __VA_ARGS__)
#define GZ_ERROR(...) gz_log_write(GZ_LOG_ERROR, __VA_ARGS__)

#endif
