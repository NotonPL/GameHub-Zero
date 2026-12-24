#include "gz_watch.h"
#include "gz_util.h"
#include "gz_log.h"
#include "gz_scanner.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/inotify.h>

/* Istotne: utworzenie/usunięcie/przeniesienie pliku oraz koniec zapisu
 * (IN_CLOSE_WRITE — duży ROM skopiowany w całości, nie w połowie). */
#define GZ_IN_MASK (IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM | \
                    IN_CLOSE_WRITE)

static void add_recursive(gz_watch *w, const char *dir, const char *rel, int depth) {
    if (depth > 5) return;
    if (inotify_add_watch(w->fd, dir, GZ_IN_MASK) < 0) {
        GZ_WARN("watch: %s: %s", dir, strerror(errno));
        return;
    }
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024], nrel[768];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        snprintf(nrel, sizeof nrel, rel[0] ? "%s/%s" : "%s", rel, e->d_name);
        if (!gz_is_dir(path)) continue;
        if (rel[0] && gz_scan_skipped(nrel)) continue;
        if (!rel[0] && gz_scan_skipped(e->d_name)) continue;
        add_recursive(w, path, nrel, depth + 1);
    }
    closedir(d);
}

int gz_watch_open(gz_watch *w, const char *root) {
    memset(w, 0, sizeof *w);
    w->fd = -1;
    if (!root || !*root) return -1;
    snprintf(w->root, sizeof w->root, "%s", root);
    w->fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->fd < 0) {
        GZ_WARN("watch: inotify_init: %s", strerror(errno));
        return -1;
    }
    add_recursive(w, root, "", 0);
    GZ_INFO("watch: nasłuch %s", root);
    return 0;
}

int gz_watch_fd(const gz_watch *w) { return w->fd; }

int gz_watch_drain(gz_watch *w) {
    if (w->fd < 0) return 0;
    char buf[4096]
        __attribute__((aligned(__alignof__(struct inotify_event))));
    int changed = 0;
    for (;;) {
        ssize_t n = read(w->fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            break;
        }
        if (n == 0) break;
        size_t off = 0;
        while (off < (size_t)n) {
            const struct inotify_event *ev = (const void *)(buf + off);
            if (ev->mask & (IN_Q_OVERFLOW | IN_IGNORED))
                changed = 1;                    /* przepełnienie = przeskanyuj */
            else if (ev->mask & GZ_IN_MASK)
                changed = 1;
            off += sizeof(struct inotify_event) + ev->len;
        }
    }
    return changed;
}

int gz_watch_refresh(gz_watch *w) {
    char root[512];
    snprintf(root, sizeof root, "%s", w->root);
    gz_watch_close(w);
    return gz_watch_open(w, root);
}

void gz_watch_close(gz_watch *w) {
    if (w->fd >= 0) {
        close(w->fd);
        w->fd = -1;
    }
}
