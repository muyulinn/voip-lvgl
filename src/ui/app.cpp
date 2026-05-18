#include "app.hpp"
#include "../tmp_path.hpp"

#include <lvgl.h>
#include <fstream>
#include <src/drivers/sdl/lv_sdl_window.h>
#include <src/drivers/sdl/lv_sdl_mouse.h>
#include <src/drivers/sdl/lv_sdl_keyboard.h>
#include <src/drivers/sdl/lv_sdl_mousewheel.h>
#include <SDL2/SDL.h>

#include <iostream>
#include <ctime>
#include <algorithm>

/* ── construction ─────────────────────────────────────────────────────────── */

App::App(const std::string& idUri, int port)
    : id_uri_(idUri), port_(port) {}

App::~App() {}

/* ── PhoneCallback (PJSIP threads → event queue) ─────────────────────────── */

void App::onCallStateChanged(pjsip_inv_state state,
                              const std::string& remoteUri) {
    PhoneEvent ev;
    ev.type      = PhoneEvent::Type::CALL_STATE;
    ev.callState = state;
    ev.uri       = remoteUri;
    events_.push(std::move(ev));
}

void App::onIncomingCall(const std::string& callerUri, bool hasVideo) {
    PhoneEvent ev;
    ev.type     = PhoneEvent::Type::INCOMING_CALL;
    ev.uri      = callerUri;
    ev.hasVideo = hasVideo;
    events_.push(std::move(ev));
}

void App::onRegistrationState(bool registered, int code) {
    PhoneEvent ev;
    ev.type      = PhoneEvent::Type::REG_STATE;
    ev.regActive = registered;
    ev.regCode   = code;
    events_.push(std::move(ev));
}

/* ── main loop ────────────────────────────────────────────────────────────── */

void App::run() {
    /* Load persistent data before UI is constructed */
    call_history_.load();
    loadRegInfo();

    /* Initialize phone (this also registers the LVGL video renderer) */
    phone_.setCallback(this);
    try {
        phone_.init(id_uri_, port_);
    } catch (pj::Error& e) {
        std::cerr << "[App] Phone init failed: " << e.info() << "\n";
        return;
    }

    /* Initialize LVGL */
    lv_init();

    /* Create SDL2 display window */
    lv_display_t* disp = lv_sdl_window_create(800, 600);
    lv_display_set_default(disp);

    /* Default group — all interactive widgets auto-join; keyboard indev sends
       keypresses to whichever widget is focused in this group */
    lv_group_t* grp = lv_group_create();
    lv_group_set_default(grp);

    /* Input devices */
    lv_indev_t* mouse = lv_sdl_mouse_create();
    (void)mouse;
    lv_indev_t* kb = lv_sdl_keyboard_create();
    lv_indev_set_group(kb, grp);
    lv_indev_t* wheel = lv_sdl_mousewheel_create();
    lv_indev_set_group(wheel, grp);

    /* Create all screens */
    screen_idle_.create(this);
    screen_incall_.create(this);
    screen_settings_.create(this);

    screen_idle_.setLocalInfo(id_uri_ + ":" + std::to_string(port_));
    screen_idle_.updateHistory(call_history_.records());
    screen_settings_.prefill(saved_reg_, saved_user_, saved_pass_);

    /* Show idle screen first */
    lv_scr_load(screen_idle_.root());

    /* LVGL tick timer via SDL (millisecond resolution) */
    lv_tick_set_cb((lv_tick_get_cb_t)SDL_GetTicks);

    /* ── Main loop ──────────────────────────────────────────────────── */
    while (!quit_ && SDL_WasInit(SDL_INIT_VIDEO)) {
        /* 1. Render LVGL */
        uint32_t delay = lv_timer_handler();

        /* 2. Drain phone events → update UI */
        events_.drain([this](const PhoneEvent& ev) { handleEvent(ev); });

        /* 3. Update video canvas (pull new frame from PJMEDIA renderer) */
        if (lv_scr_act() == screen_incall_.root()) {
            screen_incall_.remoteCanvas().tick(false);
            if (call_is_video_)
                screen_incall_.localCanvas().tick(true);

            /* Update call duration every second */
            if (call_start_ != 0) {
                unsigned secs = (unsigned)(std::time(nullptr) - call_start_);
                screen_incall_.updateDuration(secs);
            }
        }

        /* 4. Settings screen: tick device tests */
        if (lv_scr_act() == screen_settings_.root()) {
            screen_settings_.tick(phone_);
        }

        /* 5. Cap at ~60 fps */
        uint32_t sleep_ms = std::min(delay, (uint32_t)16);
        SDL_Delay(sleep_ms);
    }

    /* Cleanup */
    phone_.hangup();
    screen_idle_.destroy();
    screen_incall_.destroy();
    screen_settings_.destroy();
}

/* ── event dispatcher (main thread) ──────────────────────────────────────── */

void App::handleEvent(const PhoneEvent& ev) {
    switch (ev.type) {

    case PhoneEvent::Type::INCOMING_CALL:
        incoming_pending_  = true;
        incoming_is_video_ = ev.hasVideo;
        current_peer_ = ev.uri;
        call_history_.addIncoming(ev.uri);
        screen_idle_.updateHistory(call_history_.records());
        screen_idle_.showIncoming(ev.uri, ev.hasVideo);
        lv_scr_load(screen_idle_.root());
        break;

    case PhoneEvent::Type::CALL_STATE:
        switch (ev.callState) {
        case PJSIP_INV_STATE_CONFIRMED: {
            incoming_pending_ = false;
            current_peer_ = ev.uri;
            call_start_   = std::time(nullptr);
            call_history_.confirmConnected();
            screen_idle_.hideIncoming();
            screen_incall_.setPeer(ev.uri);
            screen_incall_.setMode(call_is_video_);
            screen_incall_.updateDuration(0);
            /* startLocalPreview() is called in dial() (outgoing) or answer() (callee)
             * before phone_.call/answer(), so by CONFIRMED the preview is already
             * running in SLOT_LOCAL and setup_vid_capture() reuses it. */
            lv_scr_load_anim(screen_incall_.root(),
                             LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
            break;
        }

        case PJSIP_INV_STATE_DISCONNECTED: {
            unsigned dur = (call_start_ != 0)
                ? static_cast<unsigned>(std::time(nullptr) - call_start_) : 0;
            call_history_.finalize(dur);
            outgoing_added_    = false;
            incoming_pending_  = false;
            incoming_is_video_ = false;
            screen_idle_.updateHistory(call_history_.records());
            call_start_    = 0;
            call_is_video_ = false;
            screen_idle_.hideIncoming();
            phone_.stopLocalPreview();
            lv_scr_load_anim(screen_idle_.root(),
                             LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
            break;
        }

        case PJSIP_INV_STATE_EARLY:
            /* EARLY fires on both sides:
               - outgoing: remote is ringing (show dialling screen)
               - incoming: we sent 180 Ringing (stay on idle/answer panel) */
            if (incoming_pending_) break;
            [[fallthrough]];
        case PJSIP_INV_STATE_CALLING:
            /* Outgoing call: add history record once, then show in-call screen */
            if (!outgoing_added_) {
                call_history_.addOutgoing(ev.uri);
                outgoing_added_ = true;
                screen_idle_.updateHistory(call_history_.records());
            }
            current_peer_ = ev.uri;
            call_start_   = 0;
            screen_incall_.setPeer(ev.uri);
            screen_incall_.setMode(call_is_video_);
            screen_incall_.updateDuration(0);
            if (lv_scr_act() != screen_incall_.root())
                lv_scr_load_anim(screen_incall_.root(),
                                 LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
            break;

        default:
            break;
        }
        break;

    case PhoneEvent::Type::REG_STATE:
        screen_settings_.setRegistered(ev.regActive, reg_uri_);
        break;
    }
}

/* ── screen navigation ────────────────────────────────────────────────────── */

void App::showIdle() {
    screen_settings_.stopTests(*this);
    lv_scr_load_anim(screen_idle_.root(),
                     LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
}

void App::showSettings() {
    lv_scr_load_anim(screen_settings_.root(),
                     LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
}

/* ── action API ───────────────────────────────────────────────────────────── */

void App::dial(const std::string& uri, bool video) {
    call_is_video_ = video;
    if (video) phone_.startLocalPreview();  // show local cam immediately
    phone_.call(uri, video);
}

void App::answer() {
    call_is_video_    = incoming_is_video_;
    incoming_pending_ = false;
    // Start local preview BEFORE phone_.answer() so that when PJSIP's
    // setup_vid_capture() runs (in the PJSIP thread after 200 OK/ACK), it finds
    // our SLOT_LOCAL preview already registered and reuses it instead of creating
    // a new one to defaultRenderDev_ (SLOT_REMOTE).
    if (call_is_video_) phone_.startLocalPreview();
    phone_.answer(incoming_is_video_);
}

void App::hangup() {
    phone_.hangup();
}

void App::registerSip(const std::string& reg, const std::string& user,
                      const std::string& pass, const std::string& realm) {
    reg_uri_ = reg;
    saveRegInfo(reg, user, pass);
    phone_.registerSip(reg, user, pass, realm);
}

void App::unregisterSip() {
    reg_uri_.clear();
    phone_.unregisterSip();
}

void App::setVolume(bool isCapture, unsigned level) {
    phone_.setVolume(isCapture, level);
}

bool App::startVideoPreview(int devId) { return phone_.startVideoPreview(devId); }
void App::stopVideoPreview()  { phone_.stopVideoPreview(); }
bool App::isVideoPreviewActive() { return phone_.isVideoPreviewActive(); }
void App::startMicLoopback()  { phone_.startMicLoopback(); }
void App::stopMicLoopback()   { phone_.stopMicLoopback(); }
void App::playSpeakerTone(std::function<void()> done_cb) {
    phone_.playSpeakerTone(std::move(done_cb));
}

/* ── registration info persistence ───────────────────────────────────────── */

static std::string kRegInfoPath() { return ipcall_tmp_path("ipcall_reginfo.txt"); }

void App::loadRegInfo() {
    std::ifstream f(kRegInfoPath());
    if (!f) return;
    std::getline(f, saved_reg_);
    std::getline(f, saved_user_);
    std::getline(f, saved_pass_);
}

void App::saveRegInfo(const std::string& reg, const std::string& user,
                      const std::string& pass) {
    std::ofstream f(kRegInfoPath(), std::ios::trunc);
    if (!f) return;
    f << reg  << '\n' << user << '\n' << pass << '\n';
}
