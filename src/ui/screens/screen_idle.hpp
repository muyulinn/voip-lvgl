#pragma once

#include <lvgl.h>
#include <string>
#include <vector>
#include "../../call_history.hpp"

class App;

// Idle screen: URI input + dial buttons + incoming call overlay.
class ScreenIdle {
public:
    void create(App* app);
    void destroy();

    lv_obj_t* root() const { return screen_; }

    // Show the incoming call notification panel.
    // is_video=true shows a video-call icon on the answer button.
    void showIncoming(const std::string& callerUri, bool is_video);
    void hideIncoming();

    // Update local info text (shown in title bar).
    void setLocalInfo(const std::string& info);

    // Rebuild the recent-calls list from the given records (newest first).
    void updateHistory(const std::vector<CallRecord>& records);

private:
    App*      app_     = nullptr;
    lv_obj_t* screen_  = nullptr;

    lv_obj_t* info_label_    = nullptr;
    lv_obj_t* uri_ta_        = nullptr;
    lv_obj_t* btn_settings_  = nullptr;
    lv_obj_t* btn_call_      = nullptr;
    lv_obj_t* btn_video_call_= nullptr;

    lv_obj_t* incoming_panel_  = nullptr;
    lv_obj_t* incoming_caller_ = nullptr;
    lv_obj_t* btn_answer_lbl_  = nullptr;  // label of answer button (updated per call type)

    lv_obj_t*              history_list_ = nullptr;
    std::vector<std::string> history_uris_;

    static void on_settings_click(lv_event_t* e);
    static void on_call_click(lv_event_t* e);
    static void on_video_call_click(lv_event_t* e);
    static void on_answer_click(lv_event_t* e);
    static void on_reject_click(lv_event_t* e);
    static void on_history_click(lv_event_t* e);
};
