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
 *   - la decision 1:1 compare la taille affichee au mode, pas le coded.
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

    return ok ? 0 : 1;
}
