/*
 * Vérifie le contrat que Kodi 21.3 (CDVDVideoCodecDRMPRIME::FindHWConfig)
 * attend d'FFmpeg 9.0.2 + série v4l2-request (SPIKE, NON PROMU) pour activer
 * le décodage stateless V4L2 Request sur les 5 codecs du patch :
 *
 *   pix_fmt      == AV_PIX_FMT_DRM_PRIME
 *   methods      &  AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX
 *   device_type  == AV_HWDEVICE_TYPE_DRM
 *
 * Étend `pkgs/ffmpeg-v4l2request/test-hwconfig.c` (h264/hevc uniquement,
 * laissé intact pour le paquet livré 6.1.6) à mpeg2, vp8 et vp9.
 *
 * Sortie : une ligne par décodeur + le nom du décodeur retenu, sur stdout.
 * Code retour : 0 si les 5 codecs exposent la config, 1 sinon.
 */
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>

#include <stdio.h>

static int check_decoder(const char *name, enum AVCodecID id)
{
    const AVCodec *codec = avcodec_find_decoder(id);
    const AVCodecHWConfig *cfg;
    int n;

    if (!codec) {
        fprintf(stderr, "FAIL %s: décodeur absent de libavcodec\n", name);
        return 1;
    }

    for (n = 0; (cfg = avcodec_get_hw_config(codec, n)); n++) {
        if (cfg->pix_fmt != AV_PIX_FMT_DRM_PRIME)
            continue;
        if (!(cfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
            continue;
        if (cfg->device_type != AV_HWDEVICE_TYPE_DRM)
            continue;

        printf("OK %s: pix_fmt=%s methods=HW_DEVICE_CTX device_type=%s\n",
               name, av_get_pix_fmt_name(cfg->pix_fmt),
               av_hwdevice_get_type_name(cfg->device_type));
        return 0;
    }

    fprintf(stderr,
            "FAIL %s: aucune hw config DRM_PRIME/HW_DEVICE_CTX/DRM "
            "(%d config(s) vue(s))\n", name, n);
    return 1;
}

int main(void)
{
    int rc = 0;

    rc |= check_decoder("h264", AV_CODEC_ID_H264);
    rc |= check_decoder("hevc", AV_CODEC_ID_HEVC);
    rc |= check_decoder("mpeg2", AV_CODEC_ID_MPEG2VIDEO);
    rc |= check_decoder("vp8", AV_CODEC_ID_VP8);
    rc |= check_decoder("vp9", AV_CODEC_ID_VP9);

    return rc;
}
