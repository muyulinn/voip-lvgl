#pragma once

#include <lvgl.h>

// Wraps an lv_canvas that displays decoded video frames from the PJMEDIA
// LVGL renderer.  Call tick() every LVGL frame to pull new video frames.
class VideoCanvas {
public:
    VideoCanvas() = default;
    ~VideoCanvas() { destroy(); }

    // Create the canvas as a child of `parent`.
    // Initial size will be set from the first frame received.
    void create(lv_obj_t* parent);

    // Resize (or create) the draw buffer to the given dimensions.
    void resize(int w, int h);

    // Poll for a new video frame and update the canvas.  Call each LVGL cycle.
    // `local` = true reads from the local-capture buffer instead of the remote
    // render buffer.  Currently a no-op until local capture source is wired up.
    void tick(bool local = false);

    // Release LVGL objects (called by destructor or when leaving incall screen).
    void destroy();

    lv_obj_t* obj() const { return canvas_; }

    // Show/hide the canvas (e.g. hide when video is not active).
    void setVisible(bool v);

private:
    lv_obj_t*      canvas_     = nullptr;
    lv_draw_buf_t* draw_buf_   = nullptr;
    int            cur_w_      = 0;
    int            cur_h_      = 0;
    int            tick_count_ = 0;
    int            got_count_  = 0;
};
