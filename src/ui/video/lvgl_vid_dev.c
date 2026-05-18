/*
 * lvgl_vid_dev.c — Custom PJMEDIA video render device with dual frame buffers.
 *
 * Registers two "devices" under the "LVGL" driver:
 *   idx 0  "LVGL Canvas Renderer"  → SLOT_REMOTE  (decoded call video)
 *   idx 1  "LVGL Local Preview"    → SLOT_LOCAL   (camera preview)
 *
 * Thread model:
 *   PJSIP decode/preview thread → strm_put_frame() → convert → g_frame_buf[slot]
 *   LVGL main thread            → acquire_frame_slot()  → VideoCanvas::tick()
 */

#include "lvgl_vid_dev.h"
#include <pjmedia-videodev/videodev.h>

#include <pjlib.h>
#include <pjmedia/format.h>
#include <stdlib.h>
#include <string.h>

/* pjmedia_format_init_video may be absent in audio-only PJMEDIA builds.
 * Provide a local implementation under a different name and alias it. */
static void lvgl_fmt_init_video(pjmedia_format *fmt,
    pj_uint32_t fmt_id, unsigned w, unsigned h,
    unsigned fps_num, unsigned fps_denum)
{
    fmt->id           = fmt_id;
    fmt->type         = PJMEDIA_TYPE_VIDEO;
    fmt->detail_type  = PJMEDIA_FORMAT_DETAIL_VIDEO;
    fmt->det.vid.size.w    = w;
    fmt->det.vid.size.h    = h;
    fmt->det.vid.fps.num   = fps_num;
    fmt->det.vid.fps.denum = fps_denum;
}
#define pjmedia_format_init_video lvgl_fmt_init_video

/* ── Dual frame buffer ──────────────────────────────────────────────────────── */

#define LVGL_VID_SLOTS  2
#define MAX_FRAME_W     1920
#define MAX_FRAME_H     1080
#define BGRA_BPP        4

static uint8_t     g_frame_buf[LVGL_VID_SLOTS][MAX_FRAME_W * MAX_FRAME_H * BGRA_BPP];
static int         g_frame_w    [LVGL_VID_SLOTS] = {0, 0};
static int         g_frame_h    [LVGL_VID_SLOTS] = {0, 0};
static int         g_frame_dirty[LVGL_VID_SLOTS] = {0, 0};
static pj_mutex_t* g_lock       [LVGL_VID_SLOTS] = {NULL, NULL};

/* lvgl_vid_dev_set_local_dev_idx() is kept for API compatibility but is now a
 * no-op: create_stream determines the slot from the factory-local rend_id
 * (0 = SLOT_REMOTE, 1 = SLOT_LOCAL) rather than the global device index. */
void lvgl_vid_dev_set_local_dev_idx(int idx) { (void)idx; }

/* ── YUV conversions → BGRA8888 ─────────────────────────────────────────────── */

static inline int clamp255(int v) {
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

static void i420_to_bgra(const uint8_t* src, int w, int h, uint8_t* dst) {
    const uint8_t* y_plane = src;
    const uint8_t* u_plane = src + w * h;
    const uint8_t* v_plane = u_plane + (w / 2) * (h / 2);

    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            int y  = y_plane[row * w + col];
            int u  = u_plane[(row >> 1) * (w >> 1) + (col >> 1)] - 128;
            int v  = v_plane[(row >> 1) * (w >> 1) + (col >> 1)] - 128;

            /* BT.601 fixed-point coefficients (shift 10) */
            int r = clamp255(y + ((v * 1436) >> 10));
            int g = clamp255(y - ((u *  352) >> 10) - ((v * 731) >> 10));
            int b = clamp255(y + ((u * 1814) >> 10));

            int idx = (row * w + col) * BGRA_BPP;
            dst[idx + 0] = (uint8_t)b;
            dst[idx + 1] = (uint8_t)g;
            dst[idx + 2] = (uint8_t)r;
            dst[idx + 3] = 0xFF;
        }
    }
}

/* YUY2 (YUYV packed): Y0 U0 Y1 V0 | Y2 U2 Y3 V2 | ... */
static void yuy2_to_bgra(const uint8_t* src, int w, int h, uint8_t* dst) {
    for (int row = 0; row < h; ++row) {
        const uint8_t* s = src + row * w * 2;
        uint8_t*       d = dst + row * w * BGRA_BPP;
        for (int col = 0; col < w; col += 2, s += 4, d += 2 * BGRA_BPP) {
            int y0 = s[0], u = s[1] - 128, y1 = s[2], v = s[3] - 128;
            int r0 = clamp255(y0 + ((v * 1436) >> 10));
            int g0 = clamp255(y0 - ((u *  352) >> 10) - ((v * 731) >> 10));
            int b0 = clamp255(y0 + ((u * 1814) >> 10));
            int r1 = clamp255(y1 + ((v * 1436) >> 10));
            int g1 = clamp255(y1 - ((u *  352) >> 10) - ((v * 731) >> 10));
            int b1 = clamp255(y1 + ((u * 1814) >> 10));
            d[0] = (uint8_t)b0; d[1] = (uint8_t)g0; d[2] = (uint8_t)r0; d[3] = 0xFF;
            d[4] = (uint8_t)b1; d[5] = (uint8_t)g1; d[6] = (uint8_t)r1; d[7] = 0xFF;
        }
    }
}

/* RGB24 (R,G,B packed, 3 bytes/pixel) → BGRA8888 */
static void rgb24_to_bgra(const uint8_t* src, int w, int h, uint8_t* dst) {
    int n = w * h;
    for (int i = 0; i < n; ++i, src += 3, dst += 4) {
        dst[0] = src[2]; /* B */
        dst[1] = src[1]; /* G */
        dst[2] = src[0]; /* R */
        dst[3] = 0xFF;   /* A */
    }
}

/* ── Public frame access API ────────────────────────────────────────────────── */

int lvgl_vid_dev_acquire_frame_slot(int slot, const uint8_t** buf, int* w, int* h) {
    if (slot < 0 || slot >= LVGL_VID_SLOTS || !g_lock[slot]) return 0;
    pj_mutex_lock(g_lock[slot]);
    if (!g_frame_dirty[slot] || g_frame_w[slot] == 0) {
        pj_mutex_unlock(g_lock[slot]);
        return 0;
    }
    g_frame_dirty[slot] = 0;
    *buf = g_frame_buf[slot];
    *w   = g_frame_w[slot];
    *h   = g_frame_h[slot];
    /* Lock stays held until lvgl_vid_dev_release_frame_slot() */
    return 1;
}

void lvgl_vid_dev_release_frame_slot(int slot) {
    if (slot >= 0 && slot < LVGL_VID_SLOTS && g_lock[slot])
        pj_mutex_unlock(g_lock[slot]);
}

/* Legacy SLOT_REMOTE wrappers — unchanged interface for CLI snapshot path */
int lvgl_vid_dev_acquire_frame(const uint8_t** buf, int* w, int* h) {
    return lvgl_vid_dev_acquire_frame_slot(LVGL_VID_SLOT_REMOTE, buf, w, h);
}

void lvgl_vid_dev_release_frame(void) {
    lvgl_vid_dev_release_frame_slot(LVGL_VID_SLOT_REMOTE);
}

int lvgl_vid_dev_copy_frame(uint8_t* dst, int dst_size, int* w, int* h) {
    if (!g_lock[LVGL_VID_SLOT_REMOTE]) return 0;
    pj_mutex_lock(g_lock[LVGL_VID_SLOT_REMOTE]);
    int sz = g_frame_w[LVGL_VID_SLOT_REMOTE] * g_frame_h[LVGL_VID_SLOT_REMOTE] * BGRA_BPP;
    if (g_frame_w[LVGL_VID_SLOT_REMOTE] == 0 || dst_size < sz) {
        pj_mutex_unlock(g_lock[LVGL_VID_SLOT_REMOTE]);
        return 0;
    }
    memcpy(dst, g_frame_buf[LVGL_VID_SLOT_REMOTE], sz);
    *w = g_frame_w[LVGL_VID_SLOT_REMOTE];
    *h = g_frame_h[LVGL_VID_SLOT_REMOTE];
    pj_mutex_unlock(g_lock[LVGL_VID_SLOT_REMOTE]);
    return 1;
}

/* 8-colour EBU colorbar in BGRA8888 */
void lvgl_vid_dev_put_colorbar(int slot, int w, int h) {
    /* BGRA bytes for each bar: White, Yellow, Cyan, Green, Magenta, Red, Blue, Black */
    static const uint8_t bars[8][3] = {
        {255, 255, 255},  /* White   */
        {  0, 255, 255},  /* Yellow  (B=0, G=255, R=255) */
        {255, 255,   0},  /* Cyan    (B=255, G=255, R=0) */
        {  0, 255,   0},  /* Green   */
        {255,   0, 255},  /* Magenta */
        {  0,   0, 255},  /* Red     (B=0, G=0, R=255)   */
        {255,   0,   0},  /* Blue    (B=255, G=0, R=0)   */
        {  0,   0,   0},  /* Black   */
    };
    if (slot < 0 || slot >= LVGL_VID_SLOTS || !g_lock[slot]) return;
    if (w <= 0 || h <= 0 || (size_t)w * h > (size_t)MAX_FRAME_W * MAX_FRAME_H) return;

    pj_mutex_lock(g_lock[slot]);
    uint8_t* buf = g_frame_buf[slot];
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            int bar = col * 8 / w;
            int idx = (row * w + col) * BGRA_BPP;
            buf[idx + 0] = bars[bar][0];
            buf[idx + 1] = bars[bar][1];
            buf[idx + 2] = bars[bar][2];
            buf[idx + 3] = 0xFF;
        }
    }
    g_frame_w    [slot] = w;
    g_frame_h    [slot] = h;
    g_frame_dirty[slot] = 1;
    pj_mutex_unlock(g_lock[slot]);
}

/* ── Stream types ───────────────────────────────────────────────────────────── */

typedef struct lvgl_factory {
    pjmedia_vid_dev_factory  base;       /* must be first */
    pj_pool_t               *pool;
    pj_pool_factory         *pf;
} lvgl_factory;

typedef struct lvgl_stream {
    pjmedia_vid_dev_stream  base;        /* must be first */
    pj_pool_t              *pool;
    pjmedia_vid_dev_param   param;
    pj_bool_t               running;
    int                     slot;        /* LVGL_VID_SLOT_REMOTE or LVGL_VID_SLOT_LOCAL */
} lvgl_stream;

/* ── Stream operations ──────────────────────────────────────────────────────── */

static pj_status_t strm_get_param(pjmedia_vid_dev_stream* s,
                                  pjmedia_vid_dev_param*  param) {
    lvgl_stream* strm = (lvgl_stream*)s;
    *param = strm->param;
    return PJ_SUCCESS;
}

static pj_status_t strm_get_cap(pjmedia_vid_dev_stream* s,
                                 pjmedia_vid_dev_cap cap, void* val) {
    (void)s; (void)cap; (void)val;
    return PJ_ENOTSUP;
}

static pj_status_t strm_set_cap(pjmedia_vid_dev_stream* s,
                                 pjmedia_vid_dev_cap cap, const void* val) {
    (void)s; (void)cap; (void)val;
    return PJ_ENOTSUP;
}

static pj_status_t strm_start(pjmedia_vid_dev_stream* s) {
    lvgl_stream* strm = (lvgl_stream*)s;
    strm->running = PJ_TRUE;
    fprintf(stderr, "[LvglVid] strm_start: slot=%d fmt=%u w=%d h=%d\n",
            strm->slot, (unsigned)strm->param.fmt.id,
            strm->param.disp_size.w, strm->param.disp_size.h);
    return PJ_SUCCESS;
}

static pj_status_t strm_get_frame(pjmedia_vid_dev_stream* s,
                                   pjmedia_frame* frame) {
    (void)s; (void)frame;
    return PJ_ENOTSUP;
}

static pj_status_t strm_put_frame(pjmedia_vid_dev_stream* s,
                                   const pjmedia_frame* frame) {
    lvgl_stream* strm = (lvgl_stream*)s;
    int slot = strm->slot;

    static int put_dbg[LVGL_VID_SLOTS] = {0, 0};
    if (++put_dbg[slot] <= 5)
        fprintf(stderr, "[LvglVid] strm_put_frame slot=%d #%d running=%d size=%u\n",
                slot, put_dbg[slot], strm->running,
                frame ? (unsigned)frame->size : 0u);

    if (!strm->running || !frame || frame->size == 0 || !g_lock[slot])
        return PJ_SUCCESS;

    int w = strm->param.disp_size.w;
    int h = strm->param.disp_size.h;

    if (w <= 0 || h <= 0 || (size_t)w * h > (size_t)MAX_FRAME_W * MAX_FRAME_H)
        return PJ_SUCCESS;

    pj_mutex_lock(g_lock[slot]);

    pj_uint32_t fmt_id = strm->param.fmt.id;
    uint8_t* dst = g_frame_buf[slot];
    if (fmt_id == PJMEDIA_FORMAT_YUY2)
        yuy2_to_bgra((const uint8_t*)frame->buf, w, h, dst);
    else if (fmt_id == PJMEDIA_FORMAT_RGB24)
        rgb24_to_bgra((const uint8_t*)frame->buf, w, h, dst);
    else
        i420_to_bgra((const uint8_t*)frame->buf, w, h, dst);

    g_frame_w    [slot] = w;
    g_frame_h    [slot] = h;
    g_frame_dirty[slot] = 1;

    pj_mutex_unlock(g_lock[slot]);
    return PJ_SUCCESS;
}

static pj_status_t strm_stop(pjmedia_vid_dev_stream* s) {
    lvgl_stream* strm = (lvgl_stream*)s;
    strm->running = PJ_FALSE;
    fprintf(stderr, "[LvglVid] strm_stop slot=%d\n", strm->slot);
    return PJ_SUCCESS;
}

static pj_status_t strm_destroy(pjmedia_vid_dev_stream* s) {
    lvgl_stream* strm = (lvgl_stream*)s;
    pj_pool_release(strm->pool);
    return PJ_SUCCESS;
}

/* Fields: get_param, get_cap, set_cap, start, get_frame, put_frame, stop, destroy */
static pjmedia_vid_dev_stream_op s_stream_op = {
    &strm_get_param,
    &strm_get_cap,
    &strm_set_cap,
    &strm_start,
    &strm_get_frame,
    &strm_put_frame,
    &strm_stop,
    &strm_destroy,
};

/* ── Factory operations ─────────────────────────────────────────────────────── */

static pj_status_t factory_init(pjmedia_vid_dev_factory* f) {
    lvgl_factory* fac = (lvgl_factory*)f;
    for (int i = 0; i < LVGL_VID_SLOTS; ++i) {
        pj_status_t st = pj_mutex_create_simple(fac->pool, "lvgl_vid", &g_lock[i]);
        if (st != PJ_SUCCESS) return st;
    }
    return PJ_SUCCESS;
}

static pj_status_t factory_destroy(pjmedia_vid_dev_factory* f) {
    lvgl_factory* fac = (lvgl_factory*)f;
    for (int i = 0; i < LVGL_VID_SLOTS; ++i) {
        if (g_lock[i]) {
            pj_mutex_destroy(g_lock[i]);
            g_lock[i] = NULL;
        }
    }
    pj_pool_release(fac->pool);
    return PJ_SUCCESS;
}

static pj_status_t factory_refresh(pjmedia_vid_dev_factory* f) {
    (void)f;
    return PJ_SUCCESS;
}

static unsigned factory_get_dev_count(pjmedia_vid_dev_factory* f) {
    (void)f;
    return LVGL_VID_SLOTS;
}

static const char* s_dev_names[LVGL_VID_SLOTS] = {
    "LVGL Canvas Renderer",
    "LVGL Local Preview",
};

static pj_status_t factory_get_dev_info(pjmedia_vid_dev_factory* f,
                                         unsigned idx,
                                         pjmedia_vid_dev_info* info) {
    (void)f;
    if (idx >= (unsigned)LVGL_VID_SLOTS) return PJMEDIA_EVID_INVDEV;

    pj_bzero(info, sizeof(*info));
    pj_ansi_strncpy(info->name, s_dev_names[idx], sizeof(info->name) - 1);
    pj_ansi_strncpy(info->driver, "LVGL", sizeof(info->driver) - 1);
    info->dir          = PJMEDIA_DIR_RENDER;
    info->has_callback = PJ_FALSE;

    info->fmt_cnt = 3;
    pjmedia_format_init_video(&info->fmt[0], PJMEDIA_FORMAT_I420,
                               640, 480, 30000, 1001);
    pjmedia_format_init_video(&info->fmt[1], PJMEDIA_FORMAT_YUY2,
                               640, 480, 30000, 1001);
    pjmedia_format_init_video(&info->fmt[2], PJMEDIA_FORMAT_RGB24,
                               640, 480, 30000, 1001);
    return PJ_SUCCESS;
}

static pj_status_t factory_default_param(pj_pool_t* pool,
                                          pjmedia_vid_dev_factory* f,
                                          unsigned idx,
                                          pjmedia_vid_dev_param* param) {
    (void)pool; (void)f;
    if (idx >= (unsigned)LVGL_VID_SLOTS) return PJMEDIA_EVID_INVDEV;

    pj_bzero(param, sizeof(*param));
    param->dir     = PJMEDIA_DIR_RENDER;
    param->rend_id = (pjmedia_vid_dev_index)idx;
    param->cap_id  = PJMEDIA_VID_INVALID_DEV;
    pjmedia_format_init_video(&param->fmt, PJMEDIA_FORMAT_I420,
                               640, 480, 30000, 1001);
    param->disp_size.w = 640;
    param->disp_size.h = 480;
    return PJ_SUCCESS;
}

/* Note: this SDK version does NOT have pj_pool_t* as first parameter. */
static pj_status_t factory_create_stream(pjmedia_vid_dev_factory*   f,
                                          pjmedia_vid_dev_param*     param,
                                          const pjmedia_vid_dev_cb*  cb,
                                          void*                      user_data,
                                          pjmedia_vid_dev_stream**   p_strm) {
    (void)cb; (void)user_data;
    lvgl_factory* fac = (lvgl_factory*)f;
    pj_pool_t* strm_pool = pj_pool_create(fac->pf, "lvgl_strm",
                                           512, 512, NULL);
    lvgl_stream* strm = (lvgl_stream*)pj_pool_zalloc(strm_pool,
                                                       sizeof(*strm));
    strm->pool    = strm_pool;
    strm->param   = *param;
    strm->running = PJ_FALSE;
    strm->base.op = &s_stream_op;

    /* param->rend_id is the factory-local device index (0 or 1); PJMEDIA
     * translates the global index before calling create_stream.
     * Device 0 = "LVGL Canvas Renderer" → SLOT_REMOTE
     * Device 1 = "LVGL Local Preview"   → SLOT_LOCAL                    */
    strm->slot = (param->rend_id == (pjmedia_vid_dev_index)LVGL_VID_SLOT_LOCAL)
                 ? LVGL_VID_SLOT_LOCAL
                 : LVGL_VID_SLOT_REMOTE;

    fprintf(stderr, "[LvglVid] create_stream rend_id=%d → slot=%d\n",
            param->rend_id, strm->slot);

    *p_strm = &strm->base;
    return PJ_SUCCESS;
}

/* Fields: init, destroy, get_dev_count, get_dev_info, default_param,
           create_stream, refresh */
static pjmedia_vid_dev_factory_op s_factory_op = {
    &factory_init,
    &factory_destroy,
    &factory_get_dev_count,
    &factory_get_dev_info,
    &factory_default_param,
    &factory_create_stream,
    &factory_refresh,
};

pjmedia_vid_dev_factory* lvgl_vid_dev_factory_create(pj_pool_factory* pf) {
    pj_pool_t* pool = pj_pool_create(pf, "lvgl_fac", 512, 512, NULL);
    lvgl_factory* fac = (lvgl_factory*)pj_pool_zalloc(pool, sizeof(*fac));
    fac->pool    = pool;
    fac->pf      = pf;
    fac->base.op = &s_factory_op;
    return &fac->base;
}
