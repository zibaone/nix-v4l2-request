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
#include <sys/stat.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* --- minimal FFmpeg / DRM stubs, matching the fields used by v4l2_request.c --- */
typedef struct AVBufferRef { void *data; void (*free)(void *opaque, uint8_t *data); void *opaque; } AVBufferRef;
typedef struct AVHWFramesContext { void *pool; } AVHWFramesContext;
static void av_buffer_pool_flush(void *p) { (void)p; }
typedef struct MockPool { AVBufferRef *(*alloc)(void *opaque); void *opaque; int fail; } MockPool;
static int cnt_buffer_unref;
static void mock_buf_free(void *opaque, uint8_t *data) { (void)opaque; (void)data; cnt_buffer_unref++; }
static void av_buffer_unref(AVBufferRef **ref)
{
    if (ref && *ref) {
        if ((*ref)->free)
            (*ref)->free((*ref)->opaque, (uint8_t *)(*ref)->data);
        free(*ref);
        *ref = NULL;
    }
}
static AVBufferRef *av_buffer_ref(AVBufferRef *ref)
{
    AVBufferRef *copy;
    if (!ref)
        return NULL;
    copy = calloc(1, sizeof(*copy));
    copy->data = ref->data;
    copy->free = mock_buf_free;
    return copy;
}
static AVBufferRef *av_buffer_pool_get(void *pool)
{
    MockPool *p = pool;
    if (!p || p->fail)
        return NULL;
    return p->alloc(p->opaque);
}
typedef struct AVCodecInternal { void *hwaccel_priv_data; } AVCodecInternal;
typedef struct AVCodecContext { AVCodecInternal *internal; AVBufferRef *hw_frames_ctx; AVBufferRef *hw_device_ctx; int active_thread_type; } AVCodecContext;
static AVBufferRef dummy_device_ctx;
static AVHWFramesContext spare_hwfc;
static AVBufferRef *mock_spare_alloc(void *opaque)
{
    AVBufferRef *r = calloc(1, sizeof(*r));
    (void)opaque;
    r->free = mock_buf_free;
    return r;
}
static MockPool spare_pool = { mock_spare_alloc, NULL, 0 };
static AVBufferRef *av_hwframe_ctx_alloc(AVBufferRef *device_ctx)
{
    AVBufferRef *r;
    (void)device_ctx;
    r = calloc(1, sizeof(*r));
    r->data = &spare_hwfc;
    r->free = mock_buf_free;
    return r;
}
static int ff_v4l2_request_frame_params(AVCodecContext *avctx, AVBufferRef *hw_frames_ctx)
{
    AVHWFramesContext *hwfc = hw_frames_ctx->data;
    (void)avctx;
    hwfc->pool = &spare_pool;
    return 0;
}
typedef struct AVFrame { uint8_t *data[8]; AVBufferRef *buf[8]; int format; int width, height; size_t crop_left, crop_top, crop_right, crop_bottom; AVBufferRef *hw_frames_ctx; } AVFrame;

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
    uint64_t diag_image_id;
} AVDRMFrameDescriptor;

enum AVPixelFormat {
    AV_PIX_FMT_NONE = -1,
    AV_PIX_FMT_NV12,
    AV_PIX_FMT_NV16,
    AV_PIX_FMT_P010,
    AV_PIX_FMT_DRM_PRIME,
};

#define AV_LOG_ERROR 16
#define AV_LOG_WARNING 24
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
    int (*reinit)(AVCodecContext *avctx);
    int recover_attempts;
} V4L2RequestContext;

typedef struct V4L2RequestDescriptor {
    AVDRMFrameDescriptor drm;
    int request_fd;
    V4L2RequestBuffer output;
    V4L2RequestBuffer capture;
    int capture_queued;
    uint64_t diag_magic, diag_image_id;
} V4L2RequestDescriptor;

#define FF_V4L2_REQUEST_DIAG_MAGIC 0x4146424352494147ULL
static uint64_t ff_v4l2_request_diag_next_image_id(void)
{
    static uint64_t next;
    return ++next;
}
static void afbc_diag_log(AVCodecContext *avctx, const char *stage, AVFrame *frame,
                          V4L2RequestDescriptor *req, int with_desc)
{
    (void)avctx; (void)stage; (void)frame; (void)req; (void)with_desc;
}

static char last_error_log[2048];
static int log_count;

static void av_log(void *avcl, int level, const char *fmt, ...)
{
    va_list ap;
    (void)avcl;
    if (level <= AV_LOG_ERROR) {
        va_start(ap, fmt);
        vsnprintf(last_error_log, sizeof(last_error_log), fmt, ap);
        va_end(ap);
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

static int mock_ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    (void)fd;
    va_start(ap, request);

    switch (request) {
    case VIDIOC_G_FMT: {
        struct v4l2_format *fmt = va_arg(ap, struct v4l2_format *);
        (void)fmt;
        va_end(ap);
        if (fail_g_fmt) {
            errno = EPERM;
            return -1;
        }
        return 0;
    }
    case VIDIOC_S_EXT_CTRLS:
        va_arg(ap, struct v4l2_ext_controls *);
        va_end(ap);
        if (fail_set_controls) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    case VIDIOC_QBUF: {
        struct v4l2_buffer *b = va_arg(ap, struct v4l2_buffer *);
        va_end(ap);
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
        va_end(ap);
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
        va_end(ap);
        cnt_request_queue++;
        if (fail_request_queue) {
            errno = EINVAL;
            return -1;
        }
        return 0;
    case MEDIA_REQUEST_IOC_REINIT:
        va_end(ap);
        cnt_reinit++;
        if (fail_reinit) {
            errno = EBUSY;
            return -1;
        }
        return 0;
    case VIDIOC_STREAMON: {
        enum v4l2_buf_type *type = va_arg(ap, enum v4l2_buf_type *);
        int output = type && is_output_type(*type);
        va_end(ap);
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
        va_end(ap);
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
        va_end(ap);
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

#define ioctl mock_ioctl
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

int ff_v4l2_request_uninit(AVCodecContext *avctx);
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
    f->avctx.hw_device_ctx = &dummy_device_ctx;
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

static void test_t0_multislice(Fixture *f)
{
    cur_test = "T0 multislice";
    fixture_init(f); reset_mock();
    CHECK(call_decode(f, 1, 0) == 0, "first slice failed");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 1, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 0, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_request_queue == 1 && cnt_reinit == 1, "queue=%d reinit=%d", cnt_request_queue, cnt_reinit);
    CHECK(f->req.capture_queued == 1, "capture_queued=%d after first slice", f->req.capture_queued);
    CHECK(last_qbuf_capture_request_fd == -1, "capture QBUF request_fd=%d", last_qbuf_capture_request_fd);
    between_slices(f); reset_mock();
    CHECK(call_decode(f, 0, 0) == 0, "intermediate slice failed");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "intermediate re-queued CAPTURE (out=%d cap=%d)", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 0, "intermediate dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(f->req.capture_queued == 1, "capture_queued=%d after intermediate slice", f->req.capture_queued);
    between_slices(f); reset_mock();
    CHECK(call_decode(f, 0, 1) == 0, "last slice failed");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "last slice out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1, "last dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "last cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0, "capture_queued=%d after last slice", f->req.capture_queued);
    CHECK(f->ctx.failed == 0 && both_streaming(f, 1), "ctx failed=%d streaming=%d/%d", f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t1_qbuf_output_fail(Fixture *f)
{
    cur_test = "T1 QBUF OUTPUT fails first slice";
    fixture_init(f); reset_mock();
    fail_qbuf_output = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 0 && cnt_dqbuf_capture == 0, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t2_qbuf_capture_fail(Fixture *f)
{
    cur_test = "T2 QBUF CAPTURE fails";
    fixture_init(f); reset_mock();
    fail_qbuf_capture = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 1, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 0 && cnt_dqbuf_capture == 0, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "ghost capture state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t3_request_queue_fail(Fixture *f)
{
    cur_test = "T3 REQUEST_QUEUE fails after QBUF CAPTURE";
    fixture_init(f); reset_mock();
    fail_request_queue = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 1 && cnt_request_queue == 1,
          "counts out=%d cap=%d req=%d", cnt_qbuf_output, cnt_qbuf_capture, cnt_request_queue);
    CHECK(cnt_dqbuf_output == 0 && cnt_dqbuf_capture == 0, "unexpected dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t4_dqbuf_output_fail_last(Fixture *f)
{
    cur_test = "T4 DQBUF OUTPUT fails last slice";
    fixture_init(f); reset_mock();
    CHECK(call_decode(f, 1, 0) == 0, "first slice failed");
    CHECK(f->req.capture_queued == 1, "capture not queued after first slice");
    between_slices(f); reset_mock();
    fail_dqbuf_output = 1;
    CHECK(call_decode(f, 0, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1, "capture not recovered (dq out=%d cap=%d)", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t5_dqbuf_capture_fail(Fixture *f)
{
    cur_test = "T5 DQBUF CAPTURE fails";
    fixture_init(f); reset_mock();
    CHECK(call_decode(f, 1, 0) == 0, "first slice failed");
    between_slices(f); reset_mock();
    fail_dqbuf_capture = 1;
    CHECK(call_decode(f, 0, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1, "double DQBUF (out=%d cap=%d)", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t6_timeout_and_close(Fixture *f)
{
    cur_test = "T6/T8 timeout then close";
    fixture_init(f); reset_mock();
    CHECK(call_decode(f, 1, 0) == 0, "first slice failed");
    between_slices(f); reset_mock();
    fail_select_timeout = 1;
    CHECK(call_decode(f, 0, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 0 && cnt_dqbuf_capture == 0, "premature DQBUF out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 0, "premature REINIT (%d)", cnt_reinit);
    CHECK(cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "premature STREAMOFF %d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 1, "driver-owned capture state lost (%d)", f->req.capture_queued);
    CHECK(f->ctx.failed == 1 && both_streaming(f, 1), "failed=%d streaming=%d/%d", f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    reset_mock();
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "uninit failed");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "close STREAMOFF %d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
    CHECK(both_streaming(f, 0), "streaming=%d/%d after close", f->ctx.output_streaming, f->ctx.capture_streaming);
}

static void test_t7_intermediate_error(Fixture *f)
{
    cur_test = "T7 intermediate slice error";
    fixture_init(f); reset_mock();
    CHECK(call_decode(f, 1, 0) == 0, "first slice failed");
    between_slices(f); reset_mock();
    fail_request_queue = 1;
    CHECK(call_decode(f, 0, 0) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 0, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_dqbuf_output == 0 && cnt_dqbuf_capture == 0, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    reset_mock();
    CHECK(call_decode(f, 0, 1) == AVERROR_INVALIDDATA, "terminal context did not fast-fail");
    CHECK(cnt_qbuf_output == 0 && cnt_qbuf_capture == 0 && cnt_dqbuf_output == 0 &&
          cnt_dqbuf_capture == 0 && cnt_reinit == 0 && cnt_request_queue == 0 &&
          cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "ioctl after terminal failure");
}

static void test_t8_close_after_stopped_error(Fixture *f)
{
    cur_test = "T8 close after already-stopped error";
    fixture_init(f); reset_mock();
    fail_qbuf_output = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(both_streaming(f, 0), "streaming=%d/%d", f->ctx.output_streaming, f->ctx.capture_streaming);
    reset_mock();
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "uninit failed");
    CHECK(cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "duplicate STREAMOFF %d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static void test_t9_close_and_new_session(Fixture *f)
{
    Fixture fresh;

    cur_test = "T9 close then new context";
    fixture_init(f); reset_mock();
    fail_qbuf_output = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "old context error path failed");
    CHECK(f->ctx.failed == 1 && both_streaming(f, 0),
          "old ctx failed=%d streaming=%d/%d", f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    reset_mock();
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "old context uninit failed");
    CHECK(cnt_close == 2, "old context close count=%d", cnt_close);

    fixture_init(&fresh); reset_mock();
    CHECK(fresh.ctx.failed == 0 && fresh.ctx.error_logged == 0 && both_streaming(&fresh, 1),
          "fresh ctx failed=%d logged=%d streaming=%d/%d",
          fresh.ctx.failed, fresh.ctx.error_logged, fresh.ctx.output_streaming, fresh.ctx.capture_streaming);
    CHECK(fresh.req.capture_queued == 0,
          "fresh descriptor capture_queued=%d", fresh.req.capture_queued);
    CHECK(call_decode(&fresh, 1, 0) == 0, "fresh first slice failed");
    CHECK(fresh.req.capture_queued == 1, "fresh capture_queued=%d", fresh.req.capture_queued);
    between_slices(&fresh);
    CHECK(call_decode(&fresh, 0, 1) == 0, "fresh last slice failed");
    CHECK(fresh.req.capture_queued == 0 && fresh.ctx.failed == 0,
          "fresh final state cap=%d failed=%d",
          fresh.req.capture_queued, fresh.ctx.failed);
    CHECK(cnt_qbuf_output == 2 && cnt_qbuf_capture == 1 &&
          cnt_dqbuf_output == 2 && cnt_dqbuf_capture == 1 &&
          cnt_reinit == 2 && cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "fresh session ioctl counts out=%d cap=%d dqout=%d dqcap=%d reinit=%d stop=%d/%d",
          cnt_qbuf_output, cnt_qbuf_capture, cnt_dqbuf_output, cnt_dqbuf_capture,
          cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
}

static void test_t10_inconsistent_reuse(Fixture *f)
{
    cur_test = "T10 descriptor reused with CAPTURE queued";
    fixture_init(f); reset_mock();
    f->req.capture_queued = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 0 && cnt_qbuf_capture == 0 && cnt_dqbuf_output == 0 &&
          cnt_dqbuf_capture == 0 && cnt_reinit == 0,
          "ioctl on inconsistent descriptor qbuf=%d/%d dqbuf=%d/%d reinit=%d",
          cnt_qbuf_output, cnt_qbuf_capture, cnt_dqbuf_output, cnt_dqbuf_capture, cnt_reinit);
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "streamoff %d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(strstr(last_error_log, "phase=capture_state") != NULL, "log: %s", last_error_log);
}

static void test_t11_buffer_error_final(Fixture *f)
{
    cur_test = "T11 V4L2_BUF_FLAG_ERROR final slice";
    fixture_init(f); reset_mock();
    dqbuf_output_flags = V4L2_BUF_FLAG_ERROR;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0, "capture_queued=%d", f->req.capture_queued);
    CHECK(f->ctx.failed == 0 && f->ctx.error_logged == 1, "failed=%d logged=%d", f->ctx.failed, f->ctx.error_logged);
    CHECK(strstr(last_error_log, "phase=buffer_error") != NULL, "log: %s", last_error_log);
    reset_mock(); between_slices(f);
    CHECK(call_decode(f, 1, 1) == 0, "request not reusable after dropped frame");
}

static void test_t12_buffer_error_nonfinal(Fixture *f)
{
    cur_test = "T12 V4L2_BUF_FLAG_ERROR non-final slice";
    fixture_init(f); reset_mock();
    dqbuf_output_flags = V4L2_BUF_FLAG_ERROR;
    CHECK(call_decode(f, 1, 0) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 0, "dqbuf out=%d cap=%d", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "streamoff %d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d", f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(strstr(last_error_log, "phase=buffer_error") != NULL, "log: %s", last_error_log);
}

static void test_t13_set_controls_error(Fixture *f)
{
    struct v4l2_ext_control ctrl = { .id = V4L2_CID_STATELESS_H264_DECODE_MODE };
    cur_test = "T13 S_EXT_CTRLS fails";
    fixture_init(f); reset_mock();
    fail_set_controls = 1;
    CHECK(v4l2_request_queue_decode(&f->avctx, &f->frame, &ctrl, 1, 1, 1) == AVERROR_INVALIDDATA,
          "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 0 && cnt_qbuf_capture == 0, "qbuf out=%d cap=%d", cnt_qbuf_output, cnt_qbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d", cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1, "state cap=%d failed=%d",
          f->req.capture_queued, f->ctx.failed);
}

static void test_t14_eintr_retry(Fixture *f)
{
    cur_test = "T14 select EINTR retry";
    fixture_init(f); reset_mock();
    inject_eintr = 1;
    CHECK(call_decode(f, 1, 1) == 0, "EINTR not retried");
    CHECK(cnt_select == 2, "select count=%d", cnt_select);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 0, "state cap=%d failed=%d",
          f->req.capture_queued, f->ctx.failed);
}

static void test_t15_reinit_fail_completed(Fixture *f)
{
    cur_test = "T15 REINIT fails after completed request";
    fixture_init(f); reset_mock();
    fail_reinit = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_qbuf_output == 1 && cnt_qbuf_capture == 1 &&
          cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1 && cnt_reinit == 1,
          "counts qbuf=%d/%d dqbuf=%d/%d reinit=%d",
          cnt_qbuf_output, cnt_qbuf_capture, cnt_dqbuf_output, cnt_dqbuf_capture, cnt_reinit);
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup streamoff=%d/%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d",
          f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(strstr(last_error_log, "phase=request_reinit") != NULL, "log: %s", last_error_log);
}

static void test_t16_reinit_fail_buffer_error(Fixture *f)
{
    cur_test = "T16 REINIT fails after V4L2_BUF_FLAG_ERROR";
    fixture_init(f); reset_mock();
    dqbuf_output_flags = V4L2_BUF_FLAG_ERROR;
    fail_reinit = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_dqbuf_output == 1 && cnt_dqbuf_capture == 1,
          "DQBUF retried (out=%d cap=%d)", cnt_dqbuf_output, cnt_dqbuf_capture);
    CHECK(cnt_reinit == 1 && cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "cleanup reinit=%d streamoff=%d/%d",
          cnt_reinit, cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->req.capture_queued == 0 && f->ctx.failed == 1 && both_streaming(f, 0),
          "state cap=%d failed=%d streaming=%d/%d",
          f->req.capture_queued, f->ctx.failed, f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(strstr(last_error_log, "buffer_error") != NULL &&
          strstr(last_error_log, "request_reinit") != NULL, "log: %s", last_error_log);
}

static void test_t17_output_stops_capture_fails_retry(Fixture *f)
{
    cur_test = "T17 STREAMOFF OUTPUT succeeds, CAPTURE fails, then retry";
    fixture_init(f); reset_mock();
    fail_request_queue = 1;
    fail_streamoff_capture = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "stop attempts out=%d cap=%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 1,
          "partial state out=%d cap=%d", f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 1,
          "device state out=%d cap=%d", dev_output_streaming, dev_capture_streaming);
    CHECK(f->ctx.failed == 1 && f->req.capture_queued == 1,
          "state capq=%d failed=%d", f->req.capture_queued, f->ctx.failed);
    reset_mock();
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "uninit failed");
    CHECK(cnt_streamoff_output == 0 && cnt_streamoff_capture == 1,
          "close retried wrong queues out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 0,
          "state after close out=%d cap=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 0,
          "device state after close out=%d cap=%d",
          dev_output_streaming, dev_capture_streaming);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static void test_t18_capture_stops_output_fails_retry(Fixture *f)
{
    cur_test = "T18 STREAMOFF CAPTURE succeeds, OUTPUT fails, then retry";
    fixture_init(f); reset_mock();
    fail_request_queue = 1;
    fail_streamoff_output = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "stop attempts out=%d cap=%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 1 && f->ctx.capture_streaming == 0,
          "partial state out=%d cap=%d", f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 1 && dev_capture_streaming == 0,
          "device state out=%d cap=%d", dev_output_streaming, dev_capture_streaming);
    CHECK(f->ctx.failed == 1 && f->req.capture_queued == 0,
          "capture state not cleared (capq=%d failed=%d)",
          f->req.capture_queued, f->ctx.failed);
    reset_mock();
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "uninit failed");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 0,
          "close retried wrong queues out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 0,
          "state after close out=%d cap=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 0,
          "device state after close out=%d cap=%d",
          dev_output_streaming, dev_capture_streaming);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static void test_t19_close_streamoff_still_failing(Fixture *f)
{
    cur_test = "T19 both STREAMOFF fail, close closes descriptors";
    fixture_init(f); reset_mock();
    fail_qbuf_output = 1;
    fail_streamoff_output = 1;
    fail_streamoff_capture = 1;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA, "return not INVALIDDATA");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "stop attempts out=%d cap=%d", cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 1 && f->ctx.capture_streaming == 1 &&
          f->ctx.failed == 1,
          "state out=%d cap=%d failed=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming, f->ctx.failed);
    CHECK(dev_output_streaming == 1 && dev_capture_streaming == 1,
          "device state out=%d cap=%d", dev_output_streaming, dev_capture_streaming);
    reset_mock();
    fail_streamoff_output = 1;
    fail_streamoff_capture = 1;
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0, "uninit failed");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1,
          "close retry STREAMOFF out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(cnt_close == 2, "descriptors not closed (%d)", cnt_close);
    CHECK(f->ctx.output_streaming == 1 && f->ctx.capture_streaming == 1 &&
          f->ctx.failed == 1,
          "state after close out=%d cap=%d failed=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming, f->ctx.failed);
    reset_mock();
    CHECK(call_decode(f, 0, 1) == AVERROR_INVALIDDATA, "failed context reused after close");
    CHECK(cnt_qbuf_output == 0 && cnt_qbuf_capture == 0 && cnt_dqbuf_output == 0 &&
          cnt_dqbuf_capture == 0 && cnt_reinit == 0 && cnt_request_queue == 0 &&
          cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "ioctl after failed close");
}

static void test_t20_init_capture_streamon_fail(Fixture *f)
{
    cur_test = "T20 OUTPUT STREAMON succeeds, CAPTURE STREAMON fails";
    fixture_init(f); reset_mock();
    dev_output_streaming = 0;
    dev_capture_streaming = 0;
    f->ctx.output_streaming = 0;
    f->ctx.capture_streaming = 0;
    fail_streamon_capture = 1;
    CHECK(v4l2_request_init_context(&f->avctx) == AVERROR(EPERM),
          "init_context did not preserve EPERM");
    CHECK(cnt_streamon_output == 1 && cnt_streamon_capture == 1,
          "streamon attempts out=%d cap=%d",
          cnt_streamon_output, cnt_streamon_capture);
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 0,
          "cleanup STREAMOFF out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 0,
          "ctx state out=%d cap=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 0,
          "device state out=%d cap=%d",
          dev_output_streaming, dev_capture_streaming);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static void test_t21_init_get_format_fail(Fixture *f)
{
    cur_test = "T21 VIDIOC_G_FMT fails with EPERM";
    fixture_init(f); reset_mock();
    dev_output_streaming = 0;
    dev_capture_streaming = 0;
    f->ctx.output_streaming = 0;
    f->ctx.capture_streaming = 0;
    fail_g_fmt = 1;
    CHECK(v4l2_request_init_context(&f->avctx) == AVERROR(EPERM),
          "init_context did not preserve EPERM from VIDIOC_G_FMT");
    CHECK(cnt_streamon_output == 0 && cnt_streamon_capture == 0,
          "unexpected STREAMON out=%d cap=%d",
          cnt_streamon_output, cnt_streamon_capture);
    CHECK(cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "unexpected STREAMOFF out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 0,
          "ctx state out=%d cap=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 0,
          "device state out=%d cap=%d",
          dev_output_streaming, dev_capture_streaming);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static void test_t22_init_output_streamon_fail(Fixture *f)
{
    cur_test = "T22 VIDIOC_STREAMON OUTPUT fails with EPERM";
    fixture_init(f); reset_mock();
    dev_output_streaming = 0;
    dev_capture_streaming = 0;
    f->ctx.output_streaming = 0;
    f->ctx.capture_streaming = 0;
    fail_streamon_output = 1;
    CHECK(v4l2_request_init_context(&f->avctx) == AVERROR(EPERM),
          "init_context did not preserve EPERM from OUTPUT STREAMON");
    CHECK(cnt_streamon_output == 1 && cnt_streamon_capture == 0,
          "unexpected STREAMON out=%d cap=%d",
          cnt_streamon_output, cnt_streamon_capture);
    CHECK(cnt_streamoff_output == 0 && cnt_streamoff_capture == 0,
          "unexpected STREAMOFF out=%d cap=%d",
          cnt_streamoff_output, cnt_streamoff_capture);
    CHECK(f->ctx.output_streaming == 0 && f->ctx.capture_streaming == 0,
          "ctx state out=%d cap=%d",
          f->ctx.output_streaming, f->ctx.capture_streaming);
    CHECK(dev_output_streaming == 0 && dev_capture_streaming == 0,
          "device state out=%d cap=%d",
          dev_output_streaming, dev_capture_streaming);
    CHECK(cnt_close == 2, "close count=%d", cnt_close);
}

static int mock_reinit_ok_cnt;
static int mock_reinit_fail_cnt;

static int mock_reinit_ok(AVCodecContext *avctx)
{
    V4L2RequestContext *ctx = avctx->internal->hwaccel_priv_data;

    mock_reinit_ok_cnt++;
    ctx->video_fd = 10;
    ctx->media_fd = 11;
    ctx->failed = 0;
    ctx->output_streaming = 1;
    ctx->capture_streaming = 1;
    dev_output_streaming = 1;
    dev_capture_streaming = 1;
    return 0;
}

static int mock_reinit_fail(AVCodecContext *avctx)
{
    V4L2RequestContext *ctx = avctx->internal->hwaccel_priv_data;

    mock_reinit_fail_cnt++;
    ctx->failed = 1;
    return AVERROR_INVALIDDATA;
}

static void test_t23_recover_restarts_session(Fixture *f)
{
    cur_test = "T23 ff_v4l2_request_recover restarts a failed session";
    fixture_init(f); reset_mock();
    mock_reinit_ok_cnt = 0;
    f->ctx.failed = 1;
    f->ctx.reinit = mock_reinit_ok;
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA,
          "failed context must not issue ioctls before recovery");
    CHECK(cnt_qbuf_output == 0 && cnt_request_queue == 0,
          "ioctl issued on failed context");
    CHECK(ff_v4l2_request_recover(&f->avctx) == 0,
          "recovery failed");
    CHECK(f->ctx.failed == 0 && mock_reinit_ok_cnt == 1 &&
          f->ctx.recover_attempts == 1,
          "state failed=%d reinit=%d attempts=%d",
          f->ctx.failed, mock_reinit_ok_cnt, f->ctx.recover_attempts);
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1 &&
          cnt_close == 2,
          "old session not released out=%d cap=%d close=%d",
          cnt_streamoff_output, cnt_streamoff_capture, cnt_close);
    CHECK(ff_v4l2_request_recover(&f->avctx) == 0 && mock_reinit_ok_cnt == 1,
          "recovery repeated on healthy context");
    CHECK(call_decode(f, 1, 1) == 0,
          "decode did not resume after recovery");
}

static void test_t24_recover_failed_reinit(Fixture *f)
{
    cur_test = "T24 recovery reinit failure stays failed";
    fixture_init(f); reset_mock();
    mock_reinit_fail_cnt = 0;
    f->ctx.failed = 1;
    f->ctx.reinit = mock_reinit_fail;
    CHECK(ff_v4l2_request_recover(&f->avctx) == AVERROR_INVALIDDATA,
          "failed reinit reported success");
    CHECK(f->ctx.failed == 1 && mock_reinit_fail_cnt == 1 &&
          f->ctx.recover_attempts == 1,
          "state failed=%d reinit=%d attempts=%d",
          f->ctx.failed, mock_reinit_fail_cnt, f->ctx.recover_attempts);
    CHECK(call_decode(f, 1, 1) == AVERROR_INVALIDDATA &&
          cnt_request_queue == 0,
          "ioctl issued after failed recovery");
    CHECK(cnt_streamoff_output == 1 && cnt_streamoff_capture == 1 &&
          cnt_close == 2,
          "new session left open after failed reinit: streamoff=%d/%d close=%d",
          cnt_streamoff_output, cnt_streamoff_capture, cnt_close);
}

static void test_t25_recover_bounded(Fixture *f)
{
    cur_test = "T25 recovery attempts are bounded";
    fixture_init(f); reset_mock();
    mock_reinit_ok_cnt = 0;
    f->ctx.failed = 1;
    f->ctx.reinit = mock_reinit_ok;
    for (int i = 0; i < V4L2_REQUEST_MAX_RECOVER; i++) {
        CHECK(ff_v4l2_request_recover(&f->avctx) == 0,
              "recovery %d failed", i);
        f->ctx.failed = 1;
    }
    CHECK(ff_v4l2_request_recover(&f->avctx) == AVERROR_INVALIDDATA,
          "unbounded recovery loop");
    CHECK(mock_reinit_ok_cnt == V4L2_REQUEST_MAX_RECOVER &&
          f->ctx.recover_attempts == V4L2_REQUEST_MAX_RECOVER,
          "reinit=%d attempts=%d",
          mock_reinit_ok_cnt, f->ctx.recover_attempts);
}

static void test_t26_recover_no_callback(Fixture *f)
{
    cur_test = "T26 recovery without codec reinit callback";
    fixture_init(f); reset_mock();
    f->ctx.failed = 1;
    f->ctx.reinit = NULL;
    CHECK(ff_v4l2_request_recover(&f->avctx) == AVERROR_INVALIDDATA,
          "recovery without callback succeeded");
    CHECK(cnt_streamoff_output == 0 && cnt_close == 0 &&
          f->ctx.recover_attempts == 0,
          "side effects without callback: streamoff=%d close=%d attempts=%d",
          cnt_streamoff_output, cnt_close, f->ctx.recover_attempts);
}

static V4L2RequestDescriptor rebind_req;
static AVBufferRef *mock_pool_alloc(void *opaque)
{
    AVBufferRef *ref;
    (void)opaque;
    ref = calloc(1, sizeof(*ref));
    if (!ref)
        return NULL;
    memset(&rebind_req, 0, sizeof(rebind_req));
    rebind_req.request_fd = 99;
    ref->data = &rebind_req;
    ref->free = mock_buf_free;
    return ref;
}

static void test_t27_rebind_frame(Fixture *f)
{
    MockPool pool = { .alloc = mock_pool_alloc };
    AVHWFramesContext hwfc = { .pool = &pool };
    AVBufferRef hwbuf = { .data = &hwfc };

    cur_test = "T27 ff_v4l2_request_rebind_frame rebinds the in-flight descriptor";
    fixture_init(f); reset_mock();
    f->avctx.hw_frames_ctx = &hwbuf;
    f->frame.buf[0] = calloc(1, sizeof(AVBufferRef));
    f->frame.buf[0]->data = &f->req;
    f->frame.buf[0]->free = mock_buf_free;
    cnt_buffer_unref = 0;
    CHECK(ff_v4l2_request_rebind_frame(NULL, &f->frame) == AVERROR(EINVAL),
          "rebind accepted NULL avctx");
    CHECK(ff_v4l2_request_rebind_frame(&f->avctx, NULL) == AVERROR(EINVAL),
          "rebind accepted NULL frame");
    CHECK(ff_v4l2_request_rebind_frame(&f->avctx, &f->frame) == 0,
          "rebind failed");
    CHECK(f->frame.buf[0] && f->frame.buf[0]->data == &rebind_req &&
          f->frame.data[0] == (uint8_t *)&rebind_req &&
          rebind_req.request_fd == 99 &&
          f->frame.format == AV_PIX_FMT_DRM_PRIME && cnt_buffer_unref == 1,
          "descriptor not rebound (unref=%d request_fd=%d)",
          cnt_buffer_unref, rebind_req.request_fd);
    av_buffer_unref(&f->frame.buf[0]);

    pool.fail = 1;
    f->frame.buf[0] = calloc(1, sizeof(AVBufferRef));
    f->frame.buf[0]->data = &f->req;
    f->frame.buf[0]->free = mock_buf_free;
    CHECK(ff_v4l2_request_rebind_frame(&f->avctx, &f->frame) == AVERROR(ENOMEM) &&
          f->frame.buf[0]->data == &f->req,
          "failed rebind lost the old descriptor");
    av_buffer_unref(&f->frame.buf[0]);
    f->avctx.hw_frames_ctx = NULL;
}


static int pool_fresh_allocs;
static AVBufferRef *pool_fresh_ref;
static V4L2RequestDescriptor pool_fresh_req;

static AVBufferRef *mock_fresh_pool_alloc(void *opaque)
{
    (void)opaque;
    pool_fresh_allocs++;
    pool_fresh_ref = calloc(1, sizeof(AVBufferRef));
    pool_fresh_ref->data = &pool_fresh_req;
    pool_fresh_ref->free = mock_buf_free;
    return pool_fresh_ref;
}

static int mock_reinit_fresh_pool(AVCodecContext *avctx)
{
    V4L2RequestContext *ctx = avctx->internal->hwaccel_priv_data;
    static MockPool fresh_pool = { mock_fresh_pool_alloc, NULL, 0 };
    static AVHWFramesContext fresh_hwfc;
    AVBufferRef *ref = calloc(1, sizeof(*ref));
    AVHWFramesContext *hwfc = calloc(1, sizeof(*hwfc));

    fresh_hwfc.pool = &fresh_pool;
    hwfc->pool = &fresh_pool;
    ref->data = &fresh_hwfc;
    ref->free = mock_buf_free;
    av_buffer_unref(&avctx->hw_frames_ctx);
    avctx->hw_frames_ctx = ref;
    free(hwfc);
    ctx->video_fd = 10;
    ctx->media_fd = 11;
    ctx->failed = 0;
    return 0;
}

static void test_t28_fd_invalidated_on_teardown(Fixture *f)
{
    cur_test = "T28 failed teardown invalidates fds and prevents double close";
    fixture_init(f); reset_mock();
    f->ctx.failed = 1;
    f->ctx.reinit = mock_reinit_fail;
    fail_streamoff_output = 1;
    fail_streamoff_capture = 1;
    CHECK(ff_v4l2_request_recover(&f->avctx) == AVERROR_INVALIDDATA,
          "recovery after failed reinit reported success");
    CHECK(f->ctx.video_fd == -1 && f->ctx.media_fd == -1,
          "fds left positive after teardown: video=%d media=%d",
          f->ctx.video_fd, f->ctx.media_fd);
    int closes = cnt_close;
    CHECK(ff_v4l2_request_uninit(&f->avctx) == 0 && cnt_close == closes,
          "second teardown closed descriptors again: %d -> %d", closes, cnt_close);
}

static void test_t29_recover_uses_fresh_frame_pool(Fixture *f)
{
    cur_test = "T29 recovery rebinds from a fresh session pool";
    fixture_init(f); reset_mock();
    pool_fresh_allocs = 0;
    static MockPool stale_pool = { NULL, NULL, 1 };
    static AVHWFramesContext stale_hwfc;
    stale_hwfc.pool = &stale_pool;
    f->avctx.hw_frames_ctx = calloc(1, sizeof(AVBufferRef));
    f->avctx.hw_frames_ctx->data = &stale_hwfc;
    f->avctx.hw_frames_ctx->free = mock_buf_free;
    f->ctx.failed = 1;
    f->ctx.reinit = mock_reinit_fresh_pool;
    f->frame.buf[0] = calloc(1, sizeof(AVBufferRef));
    f->frame.buf[0]->data = &f->req;
    f->frame.buf[0]->free = mock_buf_free;
    f->frame.data[0] = (uint8_t*)&f->req;

    int unrefs = cnt_buffer_unref;
    CHECK(ff_v4l2_request_recover(&f->avctx) == 0, "recovery failed");
    CHECK(cnt_buffer_unref > unrefs, "stale hw_frames_ctx not released on recovery");
    CHECK(ff_v4l2_request_rebind_frame(&f->avctx, &f->frame) == 0 &&
          pool_fresh_allocs == 1 && f->frame.buf[0] == pool_fresh_ref,
          "frame not rebound to fresh pool descriptor (allocs=%d)", pool_fresh_allocs);
    av_buffer_unref(&f->frame.buf[0]);
    av_buffer_unref(&f->avctx.hw_frames_ctx);
}

int main(void)
{
    Fixture f;

    test_t0_multislice(&f);
    test_t1_qbuf_output_fail(&f);
    test_t2_qbuf_capture_fail(&f);
    test_t3_request_queue_fail(&f);
    test_t4_dqbuf_output_fail_last(&f);
    test_t5_dqbuf_capture_fail(&f);
    test_t6_timeout_and_close(&f);
    test_t7_intermediate_error(&f);
    test_t8_close_after_stopped_error(&f);
    test_t9_close_and_new_session(&f);
    test_t10_inconsistent_reuse(&f);
    test_t11_buffer_error_final(&f);
    test_t12_buffer_error_nonfinal(&f);
    test_t13_set_controls_error(&f);
    test_t14_eintr_retry(&f);
    test_t15_reinit_fail_completed(&f);
    test_t16_reinit_fail_buffer_error(&f);
    test_t17_output_stops_capture_fails_retry(&f);
    test_t18_capture_stops_output_fails_retry(&f);
    test_t19_close_streamoff_still_failing(&f);
    test_t20_init_capture_streamon_fail(&f);
    test_t21_init_get_format_fail(&f);
    test_t22_init_output_streamon_fail(&f);
    test_t23_recover_restarts_session(&f);
    test_t24_recover_failed_reinit(&f);
    test_t25_recover_bounded(&f);
    test_t26_recover_no_callback(&f);
    test_t27_rebind_frame(&f);
    test_t28_fd_invalidated_on_teardown(&f);
    test_t29_recover_uses_fresh_frame_pool(&f);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("OK: T0-T29 synthetic error-state tests passed\n");
    return 0;
}
