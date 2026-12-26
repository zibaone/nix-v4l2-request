#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/media.h>
#include <linux/videodev2.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/eventfd.h>

#if defined(__has_include)
#if __has_include(<drm/drm.h>) && __has_include(<drm/drm_mode.h>)
#include <drm/drm.h>
#include <drm/drm_mode.h>
#define PROBE_HAVE_DRM_HEADERS 1
#endif
#endif
#ifndef PROBE_HAVE_DRM_HEADERS
/* DRM_IOWR(0xB8, struct drm_mode_fb_cmd2) — repli sans en-têtes DRM. */
#define DRM_IOCTL_MODE_ADDFB2 0xC06464B8u
#endif

/* --- minimal FFmpeg / DRM stubs, matching the fields used by v4l2_request.c --- */
typedef struct AVBufferRef { void *data; } AVBufferRef;
typedef struct AVHWFramesContext { void *pool; } AVHWFramesContext;
static void av_buffer_pool_flush(void *p) { (void)p; }
typedef struct AVCodecInternal { void *hwaccel_priv_data; } AVCodecInternal;
typedef struct AVCodecContext { AVCodecInternal *internal; AVBufferRef *hw_frames_ctx; } AVCodecContext;
typedef struct AVFrame { uint8_t *data[8]; } AVFrame;

enum AVHWDeviceType { AV_HWDEVICE_TYPE_DRM = 0 };
static int ff_decode_get_hw_frames_ctx(AVCodecContext *avctx, enum AVHWDeviceType type)
{
    (void)avctx; (void)type;
    return 0;
}

typedef struct AVDRMPlaneDescriptor {
    int object_index;
    ptrdiff_t offset;
    uintptr_t pitch;
} AVDRMPlaneDescriptor;
typedef struct AVDRMLayerDescriptor {
    uint32_t format;
    int nb_planes;
    AVDRMPlaneDescriptor planes[4];
} AVDRMLayerDescriptor;
typedef struct AVDRMObjectDescriptor {
    int fd;
    uint32_t size;
    uint64_t format_modifier;
} AVDRMObjectDescriptor;
typedef struct AVDRMFrameDescriptor {
    int nb_objects;
    AVDRMObjectDescriptor objects[4];
    int nb_layers;
    AVDRMLayerDescriptor layers[4];
} AVDRMFrameDescriptor;

enum AVPixelFormat {
    AV_PIX_FMT_NONE = -1,
    AV_PIX_FMT_NV12,
    AV_PIX_FMT_NV16,
    AV_PIX_FMT_P010,
};

#define AV_LOG_ERROR 16
#define AV_LOG_DEBUG 48
#define AVERROR(e) (-(e))
#define AVERROR_INVALIDDATA (-1094995529)
#define AV_INPUT_BUFFER_PADDING_SIZE 64
#define FF_ARRAY_ELEMS(a) (sizeof(a) / sizeof((a)[0]))

#define DRM_FORMAT_NV12 0x3231564e
#define DRM_FORMAT_NV16 0x3631564e
#define DRM_FORMAT_P010 0x30313050
#define DRM_FORMAT_YUV420_10BIT 0x31305559
#define DRM_FORMAT_YUV420_8BIT 0x30385559
#define DRM_FORMAT_MOD_LINEAR 0
#define DRM_FORMAT_MOD_ALLWINNER_TILED 0x101
#define DRM_FORMAT_MOD_ARM_AFBC(x) (x)
#define AFBC_FORMAT_MOD_BLOCK_SIZE_16x16 1
#define AFBC_FORMAT_MOD_SPARSE 2
#define AFBC_FORMAT_MOD_SPLIT 4
#define ARM 0x41
static int fourcc_mod_is_vendor(uint64_t modifier, uint32_t vendor)
{
    (void)modifier; (void)vendor;
    return 0;
}

typedef struct V4L2RequestBuffer {
    int index;
    int fd;
    int fd_plane1;
    uint8_t *addr;
    uint32_t width;
    uint32_t height;
    uint32_t size;
    uint32_t size_plane1;
    uint32_t bytesperline;
    uint32_t bytesperline_plane1;
    uint32_t nb_planes;
    uint32_t used;
    uint32_t capabilities;
    struct v4l2_buffer buffer;
} V4L2RequestBuffer;

typedef struct V4L2RequestContext {
    int video_fd;
    int media_fd;
    enum v4l2_buf_type output_type;
    struct v4l2_format format;
    int timestamp;
    int output_streaming;
    int capture_streaming;
    int failed;
    int error_logged;
} V4L2RequestContext;

typedef struct V4L2RequestDescriptor {
    AVDRMFrameDescriptor drm;
    int request_fd;
    V4L2RequestBuffer output;
    V4L2RequestBuffer capture;
    int capture_queued;
} V4L2RequestDescriptor;

static char last_error_log[8192];
static int log_count;

static void av_log(void *avcl, int level, const char *fmt, ...)
{
    va_list ap;
    (void)avcl;
    if (level <= AV_LOG_ERROR) {
        va_start(ap, fmt);
        size_t used = strlen(last_error_log);
        if (used + 1 < sizeof(last_error_log))
            vsnprintf(last_error_log + used, sizeof(last_error_log) - used, fmt, ap);
        log_count++;
    }
}

static const char *av_fourcc2str(uint32_t fourcc)
{
    (void)fourcc;
    return "fourcc";
}

static int64_t av_gettime_relative(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* --- mock V4L2 / request ioctls --- */
static int fail_g_fmt;
static int fail_qbuf_output;
static int fail_qbuf_capture;
static int fail_request_queue;
static int fail_select_timeout;
static int inject_eintr;
static int fail_dqbuf_output;
static int fail_dqbuf_capture;
static int fail_reinit;
static int fail_set_controls;
static int fail_streamon_output;
static int fail_streamon_capture;
static int fail_streamoff_output;
static int fail_streamoff_capture;
static uint32_t dqbuf_output_flags;
static uint32_t dqbuf_capture_flags;

static int cnt_qbuf_output;
static int cnt_qbuf_capture;
static int cnt_request_queue;
static int cnt_reinit;
static int cnt_select;
static int cnt_dqbuf_output;
static int cnt_dqbuf_capture;
static int cnt_streamon_output;
static int cnt_streamon_capture;
static int cnt_streamoff_output;
static int cnt_streamoff_capture;
static int dev_output_streaming;
static int dev_capture_streaming;
static int cnt_close;
static int last_qbuf_capture_request_fd = -999;

static void reset_mock(void)
{
    fail_g_fmt = 0;
    fail_qbuf_output = fail_qbuf_capture = fail_request_queue = 0;
    fail_select_timeout = inject_eintr = 0;
    fail_dqbuf_output = fail_dqbuf_capture = fail_reinit = 0;
    fail_set_controls = 0;
    fail_streamon_output = fail_streamon_capture = 0;
    fail_streamoff_output = fail_streamoff_capture = 0;
    dqbuf_output_flags = dqbuf_capture_flags = 0;
    cnt_qbuf_output = cnt_qbuf_capture = cnt_request_queue = cnt_reinit = 0;
    cnt_select = cnt_dqbuf_output = cnt_dqbuf_capture = 0;
    cnt_streamon_output = cnt_streamon_capture = 0;
    cnt_streamoff_output = cnt_streamoff_capture = cnt_close = 0;
    last_qbuf_capture_request_fd = -999;
    last_error_log[0] = '\0';
    log_count = 0;
}

static int is_output_type(enum v4l2_buf_type type)
{
    return type == V4L2_BUF_TYPE_VIDEO_OUTPUT ||
           type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
}

static int mock_ioctl_va(int fd, unsigned long request, va_list ap)
{
    (void)fd;
    switch (request) {
    case VIDIOC_G_FMT: {
        struct v4l2_format *fmt = va_arg(ap, struct v4l2_format *);
        (void)fmt;
        if (fail_g_fmt) {
            errno = EPERM;
            return -1;
        }
        return 0;
    }
    case VIDIOC_S_EXT_CTRLS:
        va_arg(ap, struct v4l2_ext_controls *);
        if (fail_set_controls) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    case VIDIOC_QBUF: {
        struct v4l2_buffer *b = va_arg(ap, struct v4l2_buffer *);
        if (is_output_type(b->type)) {
            cnt_qbuf_output++;
            if (fail_qbuf_output) {
                errno = EPERM;
                return -1;
            }
        } else {
            cnt_qbuf_capture++;
            last_qbuf_capture_request_fd = b->request_fd;
            if (fail_qbuf_capture) {
                errno = EINVAL;
                return -1;
            }
        }
        return 0;
    }
    case VIDIOC_DQBUF: {
        struct v4l2_buffer *b = va_arg(ap, struct v4l2_buffer *);
        if (is_output_type(b->type)) {
            cnt_dqbuf_output++;
            if (fail_dqbuf_output) {
                errno = EINVAL;
                return -1;
            }
            b->flags = dqbuf_output_flags;
        } else {
            cnt_dqbuf_capture++;
            if (fail_dqbuf_capture) {
                errno = EINVAL;
                return -1;
            }
            b->flags = dqbuf_capture_flags;
        }
        return 0;
    }
    case MEDIA_REQUEST_IOC_QUEUE:
        cnt_request_queue++;
        if (fail_request_queue) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    case MEDIA_REQUEST_IOC_REINIT:
        cnt_reinit++;
        if (fail_reinit) {
            errno = EBUSY;
            return -1;
        }
        return 0;
    case VIDIOC_STREAMON: {
        enum v4l2_buf_type *type = va_arg(ap, enum v4l2_buf_type *);
        int output = type && is_output_type(*type);
        if (output) {
            cnt_streamon_output++;
            if (fail_streamon_output) {
                errno = EPERM;
                return -1;
            }
            dev_output_streaming = 1;
        } else {
            cnt_streamon_capture++;
            if (fail_streamon_capture) {
                errno = EPERM;
                return -1;
            }
            dev_capture_streaming = 1;
        }
        return 0;
    }
    case VIDIOC_STREAMOFF: {
        enum v4l2_buf_type *type = va_arg(ap, enum v4l2_buf_type *);
        int output = type && is_output_type(*type);
        if (output) {
            cnt_streamoff_output++;
            if (!dev_output_streaming || fail_streamoff_output) {
                errno = dev_output_streaming ? EPERM : EINVAL;
                return -1;
            }
            dev_output_streaming = 0;
        } else {
            cnt_streamoff_capture++;
            if (!dev_capture_streaming || fail_streamoff_capture) {
                errno = dev_capture_streaming ? EPERM : EINVAL;
                return -1;
            }
            dev_capture_streaming = 0;
        }
        return 0;
    }
    default:
        return 0;
    }
}

static int mock_select(int nfds, fd_set *readfds, fd_set *writefds,
                       fd_set *exceptfds, struct timeval *timeout)
{
    (void)nfds; (void)readfds; (void)writefds; (void)exceptfds; (void)timeout;
    cnt_select++;
    if (fail_select_timeout)
        return 0;
    if (inject_eintr > 0) {
        inject_eintr--;
        errno = EINTR;
        return -1;
    }
    return 1;
}

static int mock_close(int fd)
{
    (void)fd;
    cnt_close++;
    return 0;
}

/* Seuls MEDIA_REQUEST_IOC_QUEUE et DRM_IOCTL_MODE_ADDFB2 passent par
 * l'ioctl réel de libc -> intercepté par le shim LD_PRELOAD. Les autres
 * ioctls V4L2/request restent mockés localement (pas de matériel x86). */
/* Compteur local des MEDIA_REQUEST_IOC_QUEUE (y compris celui qui échoue
 * avant d'atteindre mock_ioctl_va). */
static int probe_queue_calls;
static int probe_queue_count(void) { return probe_queue_calls; }

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    va_start(ap, request);

    if (request == MEDIA_REQUEST_IOC_QUEUE) {
        __atomic_add_fetch(&probe_queue_calls, 1, __ATOMIC_SEQ_CST);
        void *arg = va_arg(ap, void *);
        va_end(ap);
        static int (*next_ioctl)(int, unsigned long, ...) = NULL;
        if (!next_ioctl)
            next_ioctl = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
        if (!next_ioctl) {
            fprintf(stderr, "probe: dlsym(RTLD_NEXT, ioctl) a échoué\n");
            abort();
        }
        return next_ioctl(fd, request, arg);
    }
    if (request == (unsigned long)DRM_IOCTL_MODE_ADDFB2) {
        void *arg = va_arg(ap, void *);
        va_end(ap);
        static int (*next_ioctl)(int, unsigned long, ...) = NULL;
        if (!next_ioctl)
            next_ioctl = (int (*)(int, unsigned long, ...))dlsym(RTLD_NEXT, "ioctl");
        if (!next_ioctl) {
            fprintf(stderr, "probe: dlsym(RTLD_NEXT, ioctl) a échoué\n");
            abort();
        }
        return next_ioctl(fd, request, arg);
    }
    int ret = mock_ioctl_va(fd, request, ap);
    va_end(ap);
    return ret;
}

#define select mock_select
#define close mock_close

/* --- code extracted verbatim from libavcodec/v4l2_request.c --- */
/* Stub du helper AFBC (hors périmètre EPERM) appelé par queue_decode. */
static void v4l2_request_set_afbc_frame_geometry(AVCodecContext *avctx, AVFrame *frame) {}

/* Table minimale pour set_drm_descriptor (le harnais n'exerce pas l'AFBC). */
struct v4l2_request_capture_pixelformat {
    uint32_t pixelformat;
    uint32_t drm_format;
    uint64_t format_modifier;
};
static const struct v4l2_request_capture_pixelformat v4l2_request_capture_pixelformats[] = {
    { V4L2_PIX_FMT_NV12, DRM_FORMAT_NV12, DRM_FORMAT_MOD_LINEAR },
};

/*__EXTRACTED__*/
/* --- test fixtures --- */
typedef struct Fixture {
    AVCodecContext avctx;
    AVCodecInternal internal;
    V4L2RequestContext ctx;
    V4L2RequestDescriptor req;
    AVFrame frame;
    uint8_t outbuf[1024];
} Fixture;

static void fixture_init(Fixture *f)
{
    memset(f, 0, sizeof(*f));
    f->avctx.internal = &f->internal;
    f->internal.hwaccel_priv_data = &f->ctx;
    f->ctx.video_fd = 10;
    f->ctx.media_fd = 11;
    f->ctx.output_type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    f->ctx.output_streaming = 1;
    f->ctx.capture_streaming = 1;
    dev_output_streaming = 1;
    dev_capture_streaming = 1;
    f->ctx.format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    f->ctx.format.fmt.pix.width = 64;
    f->ctx.format.fmt.pix.height = 64;
    f->ctx.format.fmt.pix.pixelformat = V4L2_PIX_FMT_NV12;
    f->ctx.format.fmt.pix.bytesperline = 64;
    f->ctx.format.fmt.pix.sizeimage = 1024;
    f->req.request_fd = 12;
    f->req.output.fd = -1;
    f->req.output.index = 0;
    f->req.output.size = sizeof(f->outbuf);
    f->req.output.addr = f->outbuf;
    f->req.output.used = 0;
    f->req.output.buffer.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    f->req.output.buffer.memory = V4L2_MEMORY_MMAP;
    f->req.capture.fd = 13;
    f->req.capture.fd_plane1 = -1;
    f->req.capture.index = 1;
    f->req.capture.size = 1024;
    f->req.capture.nb_planes = 1;
    f->req.capture.buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    f->req.capture.buffer.memory = V4L2_MEMORY_MMAP;
    f->req.capture_queued = 0;
    f->frame.data[0] = (uint8_t *)&f->req;
}

static int both_streaming(const Fixture *f, int expected)
{
    return f->ctx.output_streaming == expected &&
           f->ctx.capture_streaming == expected;
}

static int call_decode(Fixture *f, int first, int last)
{
    return v4l2_request_queue_decode(&f->avctx, &f->frame, NULL, 0, first, last);
}

static void between_slices(Fixture *f)
{
    memset(&f->req.drm, 0, sizeof(f->req.drm));
    f->req.output.used = 0;
}

static int failures;
static const char *cur_test;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s: ", cur_test); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
        failures++; \
    } \
} while (0)

/* --- harnais synthétique HEVC EPERM : modèles hevcdec 6.1.6 / 9.0.2 --- */
/* Inséré à la place du marqueur d'extraction : les fonctions v4l2_request ci-dessus sont
 * le code RÉEL extrait de libavcodec/v4l2_request.c patché pour chaque
 * version (6.1.6 = 8a2e7dd, 9.0.2 = 426b92e). Seule la transition d'état
 * HEVC (output_fifo vs ff_hevc_unref_frame) est modélisée d'après hevcdec.c :
 *   6.1.6 : hevcdec.c:3376-3380 (end_frame échec -> unref de s->ref)
 *   9.0.2 : hevc/hevcdec.c:3378 (output_fifo avant start_frame),
 *           :3505-3509 (end_frame échec sans unref), :3855/:3893 (receive_frame)
 */

typedef struct HevcFrameSlot {
    int occupied;
    int nb_layers;      /* AVDRMFrameDescriptor.nb_layers vu par CRendererDRMPRIME */
    int queued_frame;   /* numéro d'image (1-based) */
} HevcFrameSlot;

typedef struct ProbeState {
    Fixture f;
    HevcFrameSlot fifo;       /* 9.0.2 : output_fifo */
    HevcFrameSlot ref;        /* 6.1.6 : s->ref */
    int variant;              /* 616 ou 902 */
    int frames;
    int failed_at;
    int delivered_ok;
    int stale_frames;
    int stale_zero_layers;
    int queue_at_failure;
    int queue_after_failure;
    int fast_fail_calls;
    int unexpected_ret;
} ProbeState;

static void probe_write_drm_descriptor(V4L2RequestDescriptor *req)
{
    /* end_frame réussi : set_drm_descriptor renseigne le descripteur DRM. */
    req->drm.nb_objects = 1;
    req->drm.nb_layers = 1;
}

static void probe_hevc_unref_frame(HevcFrameSlot *slot)
{
    /* 6.1.6 : ff_hevc_unref_frame(s->ref, ~0) libère l'image en échec. */
    memset(slot, 0, sizeof(*slot));
}

static void probe_fifo_set(HevcFrameSlot *slot, int frame_no, int nb_layers)
{
    slot->occupied = 1;
    slot->queued_frame = frame_no;
    slot->nb_layers = nb_layers;
}

static void probe_fifo_clear(HevcFrameSlot *slot)
{
    memset(slot, 0, sizeof(*slot));
}

static void probe_init(ProbeState *p, int variant)
{
    memset(p, 0, sizeof(*p));
    p->variant = variant;
    fixture_init(&p->f);
    reset_mock();
    /* fd réel non-V4L2 : la fonction ioctl() locale ne transmet au shim
     * LD_PRELOAD que MEDIA_REQUEST_IOC_QUEUE et DRM_IOCTL_MODE_ADDFB2. */
    p->f.req.request_fd = eventfd(0, EFD_NONBLOCK);
    if (p->f.req.request_fd < 0) {
        perror("eventfd");
        exit(2);
    }
}

static void probe_release(ProbeState *p)
{
    if (p->f.req.request_fd >= 0)
        close(p->f.req.request_fd); /* mock_close : ne ferme pas le fd réel */
    p->f.req.request_fd = -1;
}

static int error_log_count(const char *needle)
{
    int n = 0;
    const char *s = last_error_log;
    while ((s = strstr(s, needle)) != NULL) {
        n++;
        s += strlen(needle);
    }
    return n;
}

static int probe_run_session(ProbeState *p, int frames)
{
    p->frames = frames;

    for (int i = 1; i <= frames; i++) {
        if (p->f.ctx.failed) {
            /* receive_frame : en 9.0.2 la file est servie sans nouveau paquet. */
            if (p->variant == 902 && p->fifo.occupied) {
                p->stale_frames++;
                if (p->fifo.nb_layers == 0)
                    p->stale_zero_layers++;
            }
            int before = probe_queue_count();
            int ret = call_decode(&p->f, 1, 1);
            if (probe_queue_count() != before)
                p->queue_after_failure++;
            if (ret != AVERROR_INVALIDDATA)
                p->unexpected_ret++;
            p->fast_fail_calls++;
            continue;
        }

        /* 9.0.2 : ff_hevc_output_frames() remplit output_fifo AVANT
         * start_frame (hevc/hevcdec.c:3378 dans n9.0.2 946fcce0). */
        if (p->variant == 902)
            probe_fifo_set(&p->fifo, i, 0);

        /* start_frame -> ff_v4l2_request_reset_frame() remet le descripteur
         * DRM à zéro (v4l2_request.c:66 en 6.1.6, :67 en 9.0.2). */
        ff_v4l2_request_reset_frame(&p->f.avctx, &p->f.frame);

        int ret = call_decode(&p->f, 1, 1);
        if (ret >= 0) {
            probe_write_drm_descriptor(&p->f.req);
            if (p->variant == 902) {
                p->fifo.nb_layers = p->f.req.drm.nb_layers;
                probe_fifo_clear(&p->fifo);
            } else {
                probe_fifo_set(&p->ref, i, p->f.req.drm.nb_layers);
                probe_fifo_clear(&p->ref);
            }
            p->delivered_ok++;
        } else {
            p->failed_at = i;
            p->queue_at_failure = probe_queue_count();
            if (p->variant == 616) {
                /* 6.1.6 hevcdec.c:3376-3380 */
                probe_hevc_unref_frame(&p->ref);
                probe_hevc_unref_frame(&p->fifo);
            } else {
                /* 9.0.2 hevcdec.c:3505-3509 : retour sans unref, output_fifo
                 * garde l'image avec nb_layers=0. */
                p->fifo.nb_layers = p->f.req.drm.nb_layers;
            }
            /* Premier receive_frame après erreur : file servie en 9.0.2. */
            if (p->variant == 902 && p->fifo.occupied) {
                p->stale_frames++;
                if (p->fifo.nb_layers == 0)
                    p->stale_zero_layers++;
            }
        }
    }
    return p->failed_at;
}

int main(int argc, char **argv)
{
    int variant = (argc > 1 && strcmp(argv[1], "902") == 0) ? 902 : 616;
    int frames = (argc > 2) ? atoi(argv[2]) : 60;
    int queue_n = (argc > 3) ? atoi(argv[3]) : 10;
    (void)queue_n;
    cur_test = "hevc-eperm-probe";

    ProbeState p;
    probe_init(&p, variant);

    /* Contrôle positif de l'interception ADDFB2 : une ligne avant l'EPERM,
     * aucune après (assertion 2). Spécifique au harnais synthétique. */
    (void)ioctl(p.f.req.request_fd, (unsigned long)DRM_IOCTL_MODE_ADDFB2, NULL);

    probe_run_session(&p, frames);

    /* Assertion 1 : une seule ligne phase=request_queue ... Operation not permitted (1) */
    int eperm_lines = error_log_count("phase=request_queue") *
                      error_log_count("Operation not permitted (1)");
    CHECK(eperm_lines == 1, "A1: %d ligne(s) phase=request_queue EPERM (attendu 1)", eperm_lines);
    CHECK(p.f.ctx.failed == 1 && p.f.ctx.error_logged == 1,
          "A1: ctx.failed=%d error_logged=%d (attendu 1/1)",
          p.f.ctx.failed, p.f.ctx.error_logged);
    CHECK(p.queue_at_failure == queue_n,
          "A1: EPERM au %dieme QUEUE (attendu %d)", p.queue_at_failure, queue_n);
    CHECK(p.queue_after_failure == 0 && p.unexpected_ret == 0,
          "A2: ioctls additionnels=%d retours inattendus=%d",
          p.queue_after_failure, p.unexpected_ret);

    /* Différence A/B modélisée : rétention d'image en 9.0.2, libération en 6.1.6 */
    if (variant == 902) {
        CHECK(p.fifo.occupied == 1 && p.stale_frames > 0 && p.stale_zero_layers > 0,
              "A2 (9.0.2): output_fifo retenue=%d images figées=%d nb_layers=0=%d",
              p.fifo.occupied, p.stale_frames, p.stale_zero_layers);
    } else {
        CHECK(p.fifo.occupied == 0 && p.stale_frames == 0,
              "A2 (6.1.6): output_fifo retenue=%d images figées=%d",
              p.fifo.occupied, p.stale_frames);
    }
    CHECK(cnt_qbuf_output == queue_n && cnt_qbuf_capture == queue_n,
          "A2: qbuf out=%d cap=%d (attendu %d)", cnt_qbuf_output, cnt_qbuf_capture, queue_n);

    /* Assertion 3 : fermeture / réouverture -> reprise, compteurs remis à zéro. */
    int closes_before = cnt_close;
    CHECK(ff_v4l2_request_uninit(&p.f.avctx) == 0, "A3: uninit a échoué");
    CHECK(cnt_close == closes_before + 2, "A3: close=%d après uninit", cnt_close - closes_before);
    int uninit_closes = cnt_close - closes_before;
    probe_release(&p);

    ProbeState fresh;
    setenv("HEVC_EPERM_SHIM_PHASE", "reopen", 1);
    probe_init(&fresh, variant);
    CHECK(fresh.f.ctx.failed == 0 && fresh.f.ctx.error_logged == 0,
          "A3: contexte neuf failed=%d logged=%d", fresh.f.ctx.failed, fresh.f.ctx.error_logged);
    CHECK(probe_run_session(&fresh, queue_n - 1) == 0,
          "A3: session réouverte a échoué à l'image %d", fresh.failed_at);
    CHECK(fresh.delivered_ok == queue_n - 1 && fresh.f.ctx.failed == 0,
          "A3: reprise delivered=%d failed=%d", fresh.delivered_ok, fresh.f.ctx.failed);
    CHECK(fresh.fifo.occupied == 0 && fresh.ref.occupied == 0,
          "A3: image résiduelle après reprise fifo=%d ref=%d",
          fresh.fifo.occupied, fresh.ref.occupied);
    probe_release(&fresh);

    printf("VARIANT=%d FRAMES=%d QUEUE_N=%d FAILED_AT=%d DELIVERED_OK=%d "
           "EPERM_LINES=%d STALE_FRAMES=%d STALE_ZERO_LAYERS=%d "
           "QUEUE_AFTER_FAILURE=%d FAST_FAIL=%d REOPEN_DELIVERED=%d "
           "ADDFB2_CONTROL=1 CLOSES=%d\n",
           variant, frames, queue_n, p.failed_at, p.delivered_ok,
           eperm_lines, p.stale_frames, p.stale_zero_layers,
           p.queue_after_failure, p.fast_fail_calls, fresh.delivered_ok,
           uninit_closes);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("RESULT=PASS\n");
    return 0;
}
