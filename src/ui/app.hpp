#pragma once

#include <functional>
#include "../phone.hpp"
#include "../call_history.hpp"
#include "event_queue.hpp"
#include "screens/screen_idle.hpp"
#include "screens/screen_incall.hpp"
#include "screens/screen_settings.hpp"
#include <string>
#include <ctime>

// App is the root controller for the LVGL UI.
// It owns Phone, manages screen transitions, and implements PhoneCallback
// to receive events from PJSIP threads via a thread-safe EventQueue.
class App : public PhoneCallback {
public:
    App(const std::string& idUri, int port);
    ~App();

    // Enter the LVGL main loop (blocks until quit).
    void run();

    // ── Public action API (called from screen button handlers) ────────
    void dial(const std::string& uri, bool video);
    // Answer incoming call; mode (audio/video) is determined by incoming call type.
    void answer();
    void hangup();
    void registerSip(const std::string& reg, const std::string& user,
                     const std::string& pass, const std::string& realm = "*");
    void unregisterSip();
    void setVolume(bool isCapture, unsigned level);

    // Device test actions (called from ScreenSettings callbacks)
    bool startVideoPreview(int devId = -1);
    void stopVideoPreview();

    // Expose Phone for device enumeration / selection from settings screen.
    Phone& phone() { return phone_; }
    bool isVideoPreviewActive();
    void startMicLoopback();
    void stopMicLoopback();
    void playSpeakerTone(std::function<void()> done_cb);

    void showIdle();
    void showSettings();

    // Persist / restore registration credentials from /tmp/ipcall_reginfo.txt.
    void loadRegInfo();
    void saveRegInfo(const std::string& reg, const std::string& user,
                     const std::string& pass);

private:
    // PhoneCallback implementation (called from PJSIP threads → push to queue)
    void onCallStateChanged(pjsip_inv_state state,
                            const std::string& remoteUri) override;
    void onIncomingCall(const std::string& callerUri, bool hasVideo) override;
    void onRegistrationState(bool registered, int code) override;

    // Main-thread event dispatcher
    void handleEvent(const PhoneEvent& ev);

    Phone          phone_;
    EventQueue     events_;
    CallHistory    call_history_;
    std::string    id_uri_;
    int            port_;

    ScreenIdle     screen_idle_;
    ScreenInCall   screen_incall_;
    ScreenSettings screen_settings_;

    bool        quit_              = false;
    bool        call_is_video_     = false;  // current call is audio+video
    bool        incoming_is_video_ = false;  // incoming call contains video
    bool        outgoing_added_    = false;  // guard: add outgoing record only once
    bool        incoming_pending_  = false;  // true while an unanswered incoming call exists
    std::time_t call_start_        = 0;
    std::string current_peer_;
    std::string reg_uri_;

    // Last-used registration credentials (loaded from /tmp/ipcall_reginfo.txt).
    std::string saved_reg_;
    std::string saved_user_;
    std::string saved_pass_;
};
