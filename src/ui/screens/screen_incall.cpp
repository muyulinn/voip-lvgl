#include "screen_incall.hpp"
#include "../app.hpp"
#include <cstdio>

/* ── event callbacks ──────────────────────────────────────────────────────── */

void ScreenInCall::on_mute_click(lv_event_t* e) {
    ScreenInCall* self = (ScreenInCall*)lv_event_get_user_data(e);
    self->muted_ = !self->muted_;
    lv_obj_t* lbl = lv_obj_get_child(self->btn_mute_, 0);
    lv_label_set_text(lbl, self->muted_ ? LV_SYMBOL_MUTE " Unmute"
                                        : LV_SYMBOL_AUDIO " Mute");
}

void ScreenInCall::on_hangup_click(lv_event_t* e) {
    ScreenInCall* self = (ScreenInCall*)lv_event_get_user_data(e);
    self->app_->hangup();
}

/* ── create / destroy ─────────────────────────────────────────────────────── */

void ScreenInCall::create(App* app) {
    app_    = app;
    screen_ = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen_, lv_color_hex(0x0D0D1A), 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    /* ── header: peer URI + duration ────────────────────────────────── */
    lv_obj_t* header = lv_obj_create(screen_);
    lv_obj_set_size(header, LV_PCT(100), 52);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(header, lv_color_hex(0x16213E), 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(header, 16, 0);

    peer_label_ = lv_label_create(header);
    lv_label_set_text(peer_label_, "");
    lv_obj_set_style_text_color(peer_label_, lv_color_hex(0x3AAFA9), 0);
    lv_obj_set_style_text_font(peer_label_, &lv_font_montserrat_16, 0);
    lv_label_set_long_mode(peer_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(peer_label_, 1);

    duration_label_ = lv_label_create(header);
    lv_label_set_text(duration_label_, "00:00");
    lv_obj_set_style_text_color(duration_label_, lv_color_hex(0xAAAAAA), 0);
    lv_obj_set_style_text_font(duration_label_, &lv_font_montserrat_16, 0);

    /* ── content area (fills between header and control bar) ────────── */
    video_area_ = lv_obj_create(screen_);
    lv_obj_set_size(video_area_, LV_PCT(100), LV_PCT(75));
    lv_obj_align(video_area_, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_style_bg_color(video_area_, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(video_area_, 0, 0);
    lv_obj_set_style_radius(video_area_, 0, 0);
    lv_obj_set_style_pad_all(video_area_, 0, 0);
    lv_obj_set_flex_flow(video_area_, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(video_area_, 2, 0);

    /* Audio-only placeholder — shown when not video mode */
    no_video_icon_ = lv_label_create(video_area_);
    lv_label_set_text(no_video_icon_, LV_SYMBOL_CALL "\nAudio Call");
    lv_obj_set_style_text_align(no_video_icon_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(no_video_icon_, lv_color_hex(0x444466), 0);
    lv_obj_set_style_text_font(no_video_icon_, &lv_font_montserrat_28, 0);
    lv_obj_center(no_video_icon_);

    /* Video panels (30% local / 70% remote) — hidden until video mode */
    auto make_video_panel = [&](const char* label_text, int pct) -> lv_obj_t* {
        lv_obj_t* panel = lv_obj_create(video_area_);
        lv_obj_set_width(panel, LV_PCT(pct));
        lv_obj_set_height(panel, LV_PCT(100));
        lv_obj_set_style_bg_color(panel, lv_color_hex(0x0A0A14), 0);
        lv_obj_set_style_border_width(panel, 0, 0);
        lv_obj_set_style_radius(panel, 0, 0);
        lv_obj_set_style_pad_all(panel, 0, 0);
        lv_obj_t* lbl = lv_label_create(panel);
        lv_label_set_text(lbl, label_text);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0xCCCCCC), 0);
        lv_obj_set_style_bg_color(lbl, lv_color_hex(0x00000088), 0);
        lv_obj_set_style_bg_opa(lbl, LV_OPA_50, 0);
        lv_obj_set_style_pad_hor(lbl, 6, 0);
        lv_obj_set_style_pad_ver(lbl, 2, 0);
        lv_obj_set_style_radius(lbl, 4, 0);
        lv_obj_align(lbl, LV_ALIGN_TOP_LEFT, 6, 6);
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
        return panel;
    };

    local_panel_  = make_video_panel("local", 30);
    remote_panel_ = make_video_panel("remote", 70);

    local_canvas_.create(local_panel_);
    remote_canvas_.create(remote_panel_);

    /* ── control bar ─────────────────────────────────────────────────── */
    lv_obj_t* ctrl = lv_obj_create(screen_);
    lv_obj_set_size(ctrl, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_align(ctrl, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(ctrl, lv_color_hex(0x16213E), 0);
    lv_obj_set_style_border_width(ctrl, 0, 0);
    lv_obj_set_style_radius(ctrl, 0, 0);
    lv_obj_set_flex_flow(ctrl, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ctrl, LV_FLEX_ALIGN_SPACE_EVENLY,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(ctrl, 12, 0);

    auto make_ctrl_btn = [](lv_obj_t* parent, const char* text,
                             lv_color_t color, lv_event_cb_t cb, void* ud) {
        lv_obj_t* btn = lv_button_create(parent);
        lv_obj_set_size(btn, 140, 52);
        lv_obj_set_style_bg_color(btn, color, 0);
        lv_obj_set_style_radius(btn, 26, 0);
        lv_obj_t* lbl = lv_label_create(btn);
        lv_label_set_text(lbl, text);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
        lv_obj_center(lbl);
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);
        return btn;
    };

    btn_mute_   = make_ctrl_btn(ctrl, LV_SYMBOL_AUDIO " Mute",
                                 lv_color_hex(0x2C3E50), on_mute_click, this);
    btn_hangup_ = make_ctrl_btn(ctrl, LV_SYMBOL_CALL " Hangup",
                                 lv_color_hex(0xC0392B), on_hangup_click, this);
}

void ScreenInCall::destroy() {
    local_canvas_.destroy();
    remote_canvas_.destroy();
    if (screen_) {
        lv_obj_delete(screen_);
        screen_ = nullptr;
    }
}

/* ── public API ───────────────────────────────────────────────────────────── */

void ScreenInCall::setPeer(const std::string& uri) {
    if (peer_label_) lv_label_set_text(peer_label_, uri.c_str());
}

void ScreenInCall::setMode(bool is_video) {
    is_video_ = is_video;

    if (no_video_icon_) {
        if (is_video) lv_obj_add_flag(no_video_icon_, LV_OBJ_FLAG_HIDDEN);
        else          lv_obj_clear_flag(no_video_icon_, LV_OBJ_FLAG_HIDDEN);
    }
    if (local_panel_) {
        if (is_video) lv_obj_clear_flag(local_panel_, LV_OBJ_FLAG_HIDDEN);
        else          lv_obj_add_flag(local_panel_, LV_OBJ_FLAG_HIDDEN);
    }
    if (remote_panel_) {
        if (is_video) lv_obj_clear_flag(remote_panel_, LV_OBJ_FLAG_HIDDEN);
        else          lv_obj_add_flag(remote_panel_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ScreenInCall::updateDuration(unsigned secs) {
    if (!duration_label_) return;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02u:%02u", secs / 60, secs % 60);
    lv_label_set_text(duration_label_, buf);
}
