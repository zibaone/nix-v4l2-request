/*
 * eperm_ioctl_shim.c — injection reproductible d'un EPERM sur
 * MEDIA_REQUEST_IOC_QUEUE pour le protocole A/B HEVC 6.1.6 vs 9.0.2.
 *
 * Usage :
 *   cc -O2 -Wall -Wextra -shared -fPIC -ldl eperm_ioctl_shim.c -o libhevc_eperm_shim.so
 *   LD_PRELOAD=/chemin/libhevc_eperm_shim.so \
 *   HEVC_EPERM_SHIM_QUEUE_N=10 HEVC_EPERM_SHIM_LOG=/tmp/hevc-eperm-shim.log \
 *     <kodi | ffmpeg | synthetic_probe>
 *
 * Variables d'environnement :
 *   HEVC_EPERM_SHIM_QUEUE_N   : rang (1-based) du MEDIA_REQUEST_IOC_QUEUE à faire
 *                               échouer avec EPERM (défaut : 10)
 *   HEVC_EPERM_SHIM_FD        : si défini, restreint l'injection à ce fd numérique
 *   HEVC_EPERM_SHIM_LOG       : fichier de trace horodatée (QUEUE + DRM ADDFB2)
 *   HEVC_EPERM_SHIM_SYNTHETIC : =1, les QUEUE hors injection réussissent sans
 *                               appeler le noyau (réservé au harnais x86 sans V4L2)
 *   HEVC_EPERM_SHIM_PHASE     : étiquette de phase ajoutée aux lignes de trace
 *                               (ex. run1 / reopen) pour séparer les sessions.
 *
 * La trace permet de vérifier mécaniquement les assertions 1 et 2 du protocole :
 *   - une seule ligne « result=EPERM » sur MEDIA_REQUEST_IOC_QUEUE ;
 *   - aucune ligne DRM_IOCTL_MODE_ADDFB2 après cet EPERM.
 *
 * Aucune dépendance hors glibc/libdl et en-têtes Linux/DRM.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <linux/media.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#if defined(__has_include)
#if __has_include(<drm/drm.h>) && __has_include(<drm/drm_mode.h>)
#include <drm/drm.h>
#include <drm/drm_mode.h>
#define SHIM_HAVE_DRM_HEADERS 1
#endif
#endif

#ifndef SHIM_HAVE_DRM_HEADERS
/* DRM_IOWR(0xB8, struct drm_mode_fb_cmd2) sur les noyaux >= 3.3.
 * Valeur de repli si les en-têtes DRM ne sont pas installés. */
#define DRM_IOCTL_MODE_ADDFB2 0xC06464B8u
#endif

typedef int (*ioctl_fn)(int, unsigned long, ...);

static ioctl_fn resolve_real_ioctl(void)
{
    ioctl_fn fn = (ioctl_fn)dlsym(RTLD_NEXT, "ioctl");
    if (!fn) {
        fprintf(stderr, "hevc-eperm-shim: dlsym(RTLD_NEXT, ioctl) a échoué\n");
        abort();
    }
    return fn;
}

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void shim_log(const char *line)
{
    const char *path = getenv("HEVC_EPERM_SHIM_LOG");
    if (!path || !*path)
        return;
    const char *phase = getenv("HEVC_EPERM_SHIM_PHASE");
    FILE *fp = fopen(path, "a");
    if (!fp)
        return;
    flockfile(fp);
    fprintf(fp, "ts_ms=%lld pid=%d", (long long)mono_ms(), (int)getpid());
    if (phase && *phase)
        fprintf(fp, " phase=%s", phase);
    fprintf(fp, " %s\n", line);
    funlockfile(fp);
    fclose(fp);
}

int ioctl(int fd, unsigned long request, ...)
{
    static ioctl_fn real_fn;
    if (!real_fn)
        real_fn = resolve_real_ioctl();

    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);

    if (request == MEDIA_REQUEST_IOC_QUEUE) {
        static int queue_count;
        int n = __atomic_add_fetch(&queue_count, 1, __ATOMIC_SEQ_CST);
        const char *fd_filter = getenv("HEVC_EPERM_SHIM_FD");
        int fd_ok = (!fd_filter || !*fd_filter) || (atoi(fd_filter) == fd);
        const char *n_env = getenv("HEVC_EPERM_SHIM_QUEUE_N");
        int fail_n = (n_env && *n_env) ? atoi(n_env) : 10;
        const char *synthetic = getenv("HEVC_EPERM_SHIM_SYNTHETIC");

        if (fd_ok && fail_n > 0 && n == fail_n) {
            char buf[256];
            snprintf(buf, sizeof(buf),
                     "ioctl=MEDIA_REQUEST_IOC_QUEUE fd=%d n=%d result=EPERM",
                     fd, n);
            shim_log(buf);
            errno = EPERM;
            return -1;
        }
        if (synthetic && strcmp(synthetic, "1") == 0) {
            char buf[256];
            snprintf(buf, sizeof(buf),
                     "ioctl=MEDIA_REQUEST_IOC_QUEUE fd=%d n=%d result=ok(synthetic)",
                     fd, n);
            shim_log(buf);
            return 0;
        }
        int ret = real_fn(fd, request, arg);
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "ioctl=MEDIA_REQUEST_IOC_QUEUE fd=%d n=%d result=%s",
                 fd, n, ret == 0 ? "ok" : "errno");
        shim_log(buf);
        return ret;
    }

    if (request == (unsigned long)DRM_IOCTL_MODE_ADDFB2) {
        int ret = real_fn(fd, request, arg);
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "ioctl=DRM_IOCTL_MODE_ADDFB2 fd=%d result=%s",
                 fd, ret == 0 ? "ok" : "errno");
        shim_log(buf);
        return ret;
    }

    return real_fn(fd, request, arg);
}
