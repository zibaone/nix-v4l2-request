/*
 * Vérifie que l'option `afbc_mode` passée à av_hwdevice_ctx_create() atterrit
 * bien dans AVDRMDeviceContext. C'est le contrat dont dépend Kodi 0013 : il
 * publie le mode du CRTC sur le hwdevice DRM, et le hwaccel V4L2 Request le
 * relit pour décider de l'AFBC.
 *
 * device = NULL : drm_device_create() retourne avant d'ouvrir /dev/dri, donc
 * le test ne demande aucun matériel et tourne en CI x86_64 comme aarch64. Un
 * grep dans le .so ne prouverait pas le transport ; celui-ci l'exécute.
 */
#include <stdio.h>
#include <string.h>

#include <libavutil/dict.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>

static int expect_mode(const char *opt, const char *want)
{
    AVDictionary *opts = NULL;
    AVBufferRef *ref = NULL;
    AVHWDeviceContext *dev;
    AVDRMDeviceContext *drm;
    int ret;
    int ok = 1;

    if (opt)
        av_dict_set(&opts, "afbc_mode", opt, 0);

    ret = av_hwdevice_ctx_create(&ref, AV_HWDEVICE_TYPE_DRM, NULL, opts, 0);
    if (ret < 0) {
        fprintf(stderr, "afbc_mode=%s: av_hwdevice_ctx_create failed: %d\n",
                opt ? opt : "(none)", ret);
        av_dict_free(&opts);
        return 0;
    }

    dev = (AVHWDeviceContext *)ref->data;
    drm = dev->hwctx;

    if (dev->type != AV_HWDEVICE_TYPE_DRM || drm->fd != -1) {
        fprintf(stderr, "unexpected DRM context: type=%d fd=%d\n", dev->type, drm->fd);
        ok = 0;
    }

    if (want) {
        if (!drm->afbc_mode || strcmp(drm->afbc_mode, want) != 0) {
            fprintf(stderr, "afbc_mode: expected '%s', got '%s'\n", want,
                    drm->afbc_mode ? drm->afbc_mode : "(null)");
            ok = 0;
        }
    } else if (drm->afbc_mode) {
        fprintf(stderr, "afbc_mode: expected none, got '%s'\n", drm->afbc_mode);
        ok = 0;
    }

    printf("afbc_mode=%-9s -> %s\n", opt ? opt : "(none)",
           drm->afbc_mode ? drm->afbc_mode : "(null)");

    av_buffer_unref(&ref);
    av_dict_free(&opts);
    return ok;
}

int main(void)
{
    int ok = 1;

    ok &= expect_mode("3840x2160", "3840x2160");
    ok &= expect_mode("1920x1080", "1920x1080");
    ok &= expect_mode(NULL, NULL);
    /* Une valeur qui n'est pas "WxH" est refusée, pas recopiée telle quelle. */
    ok &= expect_mode("bogus", NULL);

    return ok ? 0 : 1;
}
