/*
 * Test PUR de la selection AFBC : aucune ioctl, aucun /dev/dri, aucun banc.
 *
 * Le bug K2b etait une boucle d'enumeration qui acceptait P010 (afbc=0) quand
 * P010 etait enumere avant AS01. Ce test execute la meme fonction que le
 * hwaccel v4l2_request, avec des listes d'enumeration et une table de formats
 * explicites, pour verifier :
 *   - seules les entrees .afbc sont retenues ;
 *   - l'ordre d'enumeration est respecte ;
 *   - la profondeur est respectee ;
 *   - la decision 1:1 compare la taille affichee au mode, pas le coded ;
 *   - une picture plus courte que le mode (meme largeur) reste en AFBC ;
 *   - la geometrie AFBC publie la taille visible sur l'AVFrame et le padding
 *     en crop_right/crop_bottom, sans toucher au S_FMT ni au framebuffer DRM.
 */
#include <stdint.h>
#include <stdio.h>

#include <libavutil/common.h>
#include <libdrm/drm_fourcc.h>

#include "libavcodec/v4l2_request_afbc.h"

#define AFBC10 MKTAG('A', 'S', '0', '1')
#define AFBC8  MKTAG('A', 'S', '1', '2')
#define NV12_F MKTAG('N', 'V', '1', '2')
#define P010_F MKTAG('P', '0', '1', '0')

static const struct v4l2_request_capture_pixelformat table[] = {
    { .pixelformat = NV12_F, .drm_format = DRM_FORMAT_NV12, .afbc = 0 },
    { .pixelformat = P010_F, .drm_format = DRM_FORMAT_P010, .afbc = 0 },
    { .pixelformat = AFBC10, .drm_format = DRM_FORMAT_YUV420_10BIT, .afbc = 1 },
    { .pixelformat = AFBC8, .drm_format = DRM_FORMAT_YUV420_8BIT, .afbc = 1 },
};

static int expect_format(const char *name, const uint32_t *enumerated, size_t n,
                          uint32_t expected_drm, uint32_t want)
{
    uint32_t got = 0;
    int found = v4l2_request_afbc_select(table, FF_ARRAY_ELEMS(table),
                                          enumerated, n, expected_drm, &got);

    if ((found && got == want) || (!found && want == 0)) {
        printf("%-32s -> %s\n", name, found ? "AS01" : "linear");
        return 1;
    }

    fprintf(stderr, "%s: expected %08x, got found=%d format=%08x\n",
            name, want, found, got);
    return 0;
}

static int expect_display(const char *name, unsigned mode_w, unsigned mode_h,
                           unsigned display_w, unsigned display_h, int want)
{
    int got = v4l2_request_afbc_display_match(mode_w, mode_h, display_w, display_h);

    if (got == want) {
        printf("%-32s -> %d\n", name, got);
        return 1;
    }
    fprintf(stderr, "%s: mode %ux%u display %ux%u: expected %d, got %d\n",
            name, mode_w, mode_h, display_w, display_h, want, got);
    return 0;
}

static int expect_geometry(const char *name, int capture_w, int capture_h,
                           int visible_w, int visible_h,
                           int want_found, int want_w, int want_h,
                           int want_right, int want_bottom)
{
    struct v4l2_request_afbc_geometry geo;
    int found = v4l2_request_afbc_geometry(capture_w, capture_h,
                                           visible_w, visible_h, &geo);

    if (found != want_found) {
        fprintf(stderr, "%s: expected found=%d, got %d\n", name, want_found, found);
        return 0;
    }
    if (!want_found) {
        printf("%-32s -> refuse (AVFrame intact)\n", name);
        return 1;
    }

    if (geo.width != want_w || geo.height != want_h ||
        geo.crop_left != 0 || geo.crop_top != 0 ||
        geo.crop_right != want_right || geo.crop_bottom != want_bottom) {
        fprintf(stderr,
                "%s: capture %dx%d visible %dx%d: expected %dx%d crop %d/%d, got %dx%d crop %d/%d\n",
                name, capture_w, capture_h, visible_w, visible_h,
                want_w, want_h, want_right, want_bottom,
                geo.width, geo.height, geo.crop_right, geo.crop_bottom);
        return 0;
    }

    printf("%-32s -> %dx%d crop_right=%d crop_bottom=%d\n", name,
           geo.width, geo.height, geo.crop_right, geo.crop_bottom);
    return 1;
}

int main(void)
{
    const uint32_t p010_then_as01[] = { P010_F, AFBC10 };
    const uint32_t as01_then_p010[] = { AFBC10, P010_F };
    const uint32_t p010_only[] = { P010_F };
    const uint32_t as12_only[] = { AFBC8 };
    const uint32_t nv12_only[] = { NV12_F };
    const uint32_t empty[] = { 0 };
    int ok = 1;

    ok &= expect_format("P010 before AS01", p010_then_as01, 2,
                        DRM_FORMAT_YUV420_10BIT, AFBC10);
    ok &= expect_format("AS01 before P010", as01_then_p010, 2,
                        DRM_FORMAT_YUV420_10BIT, AFBC10);
    ok &= expect_format("P010 only", p010_only, 1,
                        DRM_FORMAT_YUV420_10BIT, 0);
    ok &= expect_format("AS12 only on 10 bits", as12_only, 1,
                        DRM_FORMAT_YUV420_10BIT, 0);
    ok &= expect_format("NV12 only", nv12_only, 1,
                        DRM_FORMAT_YUV420_10BIT, 0);
    ok &= expect_format("no format", empty, 0,
                        DRM_FORMAT_YUV420_10BIT, 0);

    ok &= expect_display("display == mode", 3840, 2160, 3840, 2160, 1);
    /* HEVC code 3840x2176 ; la decision porte sur la taille affichee. */
    ok &= expect_display("coded padding ignored", 3840, 2160, 3840, 2160, 1);
    ok &= expect_display("different mode", 1280, 720, 3840, 2160, 0);
    ok &= expect_display("no mode", 0, 0, 3840, 2160, 0);
    /* Un VOD 3840x1606 tient dans le mode 3840x2160 : lignes de padding. */
    ok &= expect_display("visible below mode", 3840, 2160, 3840, 1606, 1);
    /* Au-dela du mode, ou a une autre largeur : scaler VI, donc lineaire. */
    ok &= expect_display("visible above mode", 3840, 2160, 3840, 2200, 0);
    ok &= expect_display("narrower display", 3840, 2160, 1920, 1080, 0);

    /* Geometrie AFBC : le S_FMT suit le mode, l'AVFrame suit le visible. */
    ok &= expect_geometry("VOD 1606 dans 2160", 3840, 2160, 3840, 1606,
                          1, 3840, 1606, 0, 554);
    /* HEVC 4K : 3840x2176 code pour 3840x2160 affiche. */
    ok &= expect_geometry("coded CTU padding", 3840, 2176, 3840, 2160,
                          1, 3840, 2160, 0, 16);
    ok &= expect_geometry("largeur de padding", 3860, 2160, 3840, 2160,
                          1, 3840, 2160, 20, 0);
    ok &= expect_geometry("visible == capture", 3840, 2160, 3840, 2160,
                          1, 3840, 2160, 0, 0);
    /* Visible plus grand que le tampon : on ne touche pas a l'AVFrame. */
    ok &= expect_geometry("visible beyond capture", 3840, 2160, 3840, 2200,
                          0, 0, 0, 0, 0);
    ok &= expect_geometry("missing size", 0, 0, 3840, 2160,
                          0, 0, 0, 0, 0);

    return ok ? 0 : 1;
}
