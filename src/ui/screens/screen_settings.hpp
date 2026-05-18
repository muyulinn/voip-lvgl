#pragma once

#include <lvgl.h>
#include <atomic>
#include <string>
#include <vector>
#include "../video/video_canvas.hpp"

class App;
class Phone;

// Settings screen: SIP registration + volume controls + device test + back button.
class ScreenSettings {
public:
    void create(App* app);
    void destroy();

    lv_obj_t* root() const { return screen_; }

    void setRegistered(bool reg, const std::string& registrar = "");

    // Pre-populate the registration fields with saved credentials.
    void prefill(const std::string& reg, const std::string& user,
                 const std::string& pass);

    // Called every LVGL frame while settings screen is active.
    // Handles: camera preview tick, mic level update, speaker-done flag.
    void tick(Phone& phone);

    // Stop all running tests and reset button states.
    void stopTests(App& app);

    bool isVideoTesting() const { return video_testing_; }
    bool isMicTesting()   const { return mic_testing_; }

private:
    App*      app_    = nullptr;
    lv_obj_t* screen_ = nullptr;

    // ── SIP registration ──────────────────────────────────────────────
    lv_obj_t* reg_ta_       = nullptr;
    lv_obj_t* user_ta_      = nullptr;
    lv_obj_t* pass_ta_      = nullptr;
    lv_obj_t* btn_register_ = nullptr;
    lv_obj_t* btn_unreg_    = nullptr;
    lv_obj_t* reg_status_   = nullptr;

    // ── Volume ────────────────────────────────────────────────────────
    lv_obj_t* slider_out_   = nullptr;
    lv_obj_t* slider_in_    = nullptr;

    // ── Device test ───────────────────────────────────────────────────
    lv_obj_t* drop_spk_      = nullptr;   // Speaker device dropdown
    lv_obj_t* btn_spk_test_  = nullptr;   // Speaker test
    lv_obj_t* drop_mic_      = nullptr;   // Mic device dropdown
    lv_obj_t* btn_mic_test_  = nullptr;   // Mic loopback toggle
    lv_obj_t* vu_bar_        = nullptr;   // Mic signal level bar
    lv_obj_t* drop_vid_      = nullptr;   // Camera device dropdown
    lv_obj_t* btn_vid_test_  = nullptr;   // Camera preview toggle
    lv_obj_t* vid_err_lbl_   = nullptr;   // Error message shown on preview failure
    VideoCanvas video_preview_;            // Preview canvas in settings

    std::vector<int> spk_dev_ids_;  // playback device IDs matching drop_spk_
    std::vector<int> mic_dev_ids_;  // capture device IDs matching drop_mic_
    std::vector<int> vid_dev_ids_;  // video capture IDs matching drop_vid_

    bool           mic_testing_       = false;
    bool           video_testing_     = false;
    std::atomic<bool> speaker_done_   {false};  // set by background thread

    // Callbacks
    static void on_back_click(lv_event_t* e);
    static void on_register_click(lv_event_t* e);
    static void on_unregister_click(lv_event_t* e);
    static void on_vol_out_change(lv_event_t* e);
    static void on_vol_in_change(lv_event_t* e);
    static void on_spk_test_click(lv_event_t* e);
    static void on_mic_test_click(lv_event_t* e);
    static void on_vid_test_click(lv_event_t* e);
};
