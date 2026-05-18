#include "video_canvas.hpp"
#include "lvgl_vid_dev.h"
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include "../../tmp_path.hpp"

static FILE* s_dbg = nullptr;
static void canvas_log(const char* fmt, ...) {
    if (!s_dbg) {
        s_dbg = fopen(ipcall_tmp_path("ipcall_canvas_debug.txt").c_str(), "a");
        if (!s_dbg) return;
    }
    va_list ap; va_start(ap, fmt); vfprintf(s_dbg, fmt, ap); va_end(ap);
    fflush(s_dbg);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

void VideoCanvas::create(lv_obj_t* parent) {
    canvas_ = lv_canvas_create(parent);
    lv_obj_center(canvas_);
    lv_obj_add_flag(canvas_, LV_OBJ_FLAG_HIDDEN);  // hidden until first frame
}

void VideoCanvas::resize(int w, int h) {
    if (w == cur_w_ && h == cur_h_) return;

    lv_draw_buf_t * new_buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!new_buf) return;

    lv_draw_buf_t * old_buf = draw_buf_;
    draw_buf_ = new_buf;

    lv_canvas_set_draw_buf(canvas_, draw_buf_);
    lv_obj_set_size(canvas_, w, h);
    cur_w_ = w;
    cur_h_ = h;

    if (old_buf) lv_draw_buf_destroy(old_buf);

    // Scale the canvas to fit within its parent panel so it never overflows.
    // lv_obj_update_layout ensures the panel has its final flex-computed size
    // before we read it (first frame often arrives before the first layout pass).
    // Pivot must be set to canvas centre so the scaled image stays centred;
    // LVGL's default pivot is (0,0) = top-left, which shifts the content.
    lv_obj_t* parent = lv_obj_get_parent(canvas_);
    if (parent && w > 0 && h > 0) {
        lv_obj_update_layout(parent);
        int32_t pw = lv_obj_get_content_width(parent);
        int32_t ph = lv_obj_get_content_height(parent);
        if (pw > 0 && ph > 0) {
            int32_t sx = (pw * 256) / w;
            int32_t sy = (ph * 256) / h;
            lv_obj_set_style_transform_pivot_x(canvas_, w / 2, 0);
            lv_obj_set_style_transform_pivot_y(canvas_, h / 2, 0);
            lv_obj_set_style_transform_scale(canvas_, LV_MIN(sx, sy), 0);
        }
    }
}

void VideoCanvas::tick(bool local) {
    if (!canvas_) return;

    const uint8_t* frame_buf = nullptr;
    int w = 0, h = 0;

    int slot = local ? LVGL_VID_SLOT_LOCAL : LVGL_VID_SLOT_REMOTE;
    int got = lvgl_vid_dev_acquire_frame_slot(slot, &frame_buf, &w, &h);
    ++tick_count_;
    if (got) {
        ++got_count_;
        if (got_count_ <= 5)
            canvas_log("[Canvas] GOT FRAME #%d (tick=%d) w=%d h=%d draw_buf=%p\n",
                       got_count_, tick_count_, w, h, (void*)draw_buf_);
    } else if (tick_count_ <= 5 || (tick_count_ % 300 == 0)) {
        canvas_log("[Canvas] tick #%d no frame (got_count=%d)\n",
                   tick_count_, got_count_);
    }
    if (!got) {
        // After ~1 second with no frames, show a blue diagnostic pattern so the
        // user can tell "canvas renders but remote sends no video" vs "canvas broken".
        if (tick_count_ == 60 && got_count_ == 0) {
            canvas_log("[Canvas] no frame after 60 ticks — drawing test pattern\n");
            resize(320, 240);
            if (draw_buf_ && draw_buf_->data) {
                uint32_t stride = draw_buf_->header.stride;
                for (int row = 0; row < 240; ++row) {
                    uint8_t* line = static_cast<uint8_t*>(draw_buf_->data) + (size_t)row * stride;
                    for (int col = 0; col < 320; ++col) {
                        line[col*4+0] = 200; /* B */
                        line[col*4+1] = 100; /* G */
                        line[col*4+2] = 20;  /* R */
                        line[col*4+3] = 0xFF;/* A */
                    }
                }
                lv_obj_clear_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
                lv_obj_invalidate(canvas_);
            }
        }
        return;
    }

    // Ensure canvas buffer matches the incoming frame dimensions.
    resize(w, h);

    if (draw_buf_ && draw_buf_->data && frame_buf) {
        // Copy row-by-row to respect LVGL's stride (may differ from w*4 due to alignment).
        uint32_t stride = draw_buf_->header.stride;
        for (int row = 0; row < h; ++row) {
            std::memcpy(static_cast<uint8_t*>(draw_buf_->data) + (size_t)row * stride,
                        frame_buf + (size_t)row * w * 4,
                        (size_t)w * 4);
        }
        if (got_count_ == 1)
            canvas_log("[Canvas] first memcpy done stride=%u w=%d h=%d\n", stride, w, h);
        lv_obj_clear_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(canvas_);
    } else if (got_count_ <= 3) {
        canvas_log("[Canvas] got frame but draw_buf_=%p data=%p frame_buf=%p\n",
                   (void*)draw_buf_,
                   draw_buf_ ? (void*)draw_buf_->data : nullptr,
                   (void*)frame_buf);
    }

    lvgl_vid_dev_release_frame_slot(slot);
}

void VideoCanvas::destroy() {
    if (draw_buf_) {
        lv_draw_buf_destroy(draw_buf_);
        draw_buf_ = nullptr;
    }
    // lv_obj is owned by LVGL tree; deleted when parent is deleted.
    canvas_ = nullptr;
    cur_w_ = cur_h_ = 0;
}

void VideoCanvas::setVisible(bool v) {
    if (!canvas_) return;
    if (v) lv_obj_clear_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
    else   lv_obj_add_flag(canvas_, LV_OBJ_FLAG_HIDDEN);
}
