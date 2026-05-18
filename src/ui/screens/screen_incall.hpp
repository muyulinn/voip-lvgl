#pragma once

#include <lvgl.h>
#include "../video/video_canvas.hpp"
#include <string>

class App;

// In-call screen: video canvas + call controls + duration timer.
// Two modes:
//   audio — shows "Audio Call" placeholder + Mute + Hangup buttons
//   video — shows 30% local | 70% remote canvas + Mute + Hangup buttons
class ScreenInCall {
public:
    void create(App* app);
    void destroy();

    lv_obj_t* root() const { return screen_; }

    // Update the peer URI label.
    void setPeer(const std::string& uri);

    // Configure the screen for audio or video mode.
    void setMode(bool is_video);

    // Update the call duration label.  Call each second.
    void updateDuration(unsigned seconds);

    // Access canvases for tick() calls from App main loop.
    VideoCanvas& remoteCanvas() { return remote_canvas_; }
    VideoCanvas& localCanvas()  { return local_canvas_; }

private:
    App*        app_     = nullptr;
    lv_obj_t*   screen_  = nullptr;

    lv_obj_t*   peer_label_     = nullptr;
    lv_obj_t*   duration_label_ = nullptr;
    lv_obj_t*   no_video_icon_  = nullptr;

    lv_obj_t*   video_area_   = nullptr;
    lv_obj_t*   local_panel_  = nullptr;
    lv_obj_t*   remote_panel_ = nullptr;

    lv_obj_t*   btn_mute_    = nullptr;
    lv_obj_t*   btn_hangup_  = nullptr;

    VideoCanvas local_canvas_;
    VideoCanvas remote_canvas_;
    bool        muted_    = false;
    bool        is_video_ = false;

    static void on_mute_click(lv_event_t* e);
    static void on_hangup_click(lv_event_t* e);
};
