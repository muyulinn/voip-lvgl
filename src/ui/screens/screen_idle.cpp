#include "screen_idle.hpp"
#include "../app.hpp"
#include <cstdio>
#include <ctime>

/* ── helpers ──────────────────────────────────────────────────────────────── */

static lv_obj_t* make_button(lv_obj_t* parent, const char* text,
                              lv_event_cb_t cb, void* user_data) {
    lv_obj_t* btn = lv_button_create(parent);
    lv_obj_set_width(btn, LV_PCT(45));
    lv_obj_set_height(btn, 50);
    lv_obj_t* lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    return btn;
}

/* ── event callbacks ──────────────────────────────────────────────────────── */

void ScreenIdle::on_settings_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    self->app_->showSettings();
}

void ScreenIdle::on_call_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    const char* uri  = lv_textarea_get_text(self->uri_ta_);
    if (uri && *uri) self->app_->dial(uri, false);
}

void ScreenIdle::on_video_call_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    const char* uri  = lv_textarea_get_text(self->uri_ta_);
    if (uri && *uri) self->app_->dial(uri, true);
}

void ScreenIdle::on_answer_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    self->app_->answer();
}

void ScreenIdle::on_reject_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    self->app_->hangup();
}

/* ── create / destroy ─────────────────────────────────────────────────────── */

void ScreenIdle::create(App* app) {
    app_    = app;
    screen_ = lv_obj_create(NULL);

    lv_obj_set_style_bg_color(screen_, lv_color_hex(0x1A1A2E), 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    /* ── title bar ──────────────────────────────────────────────────── */
    lv_obj_t* title = lv_label_create(screen_);
    lv_label_set_text(title, "IP Phone");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 16);

    btn_settings_ = lv_button_create(screen_);
    lv_obj_set_size(btn_settings_, 44, 36);
    lv_obj_align(btn_settings_, LV_ALIGN_TOP_RIGHT, -12, 10);
    lv_obj_set_style_bg_color(btn_settings_, lv_color_hex(0x2C3E50), 0);
    lv_obj_set_style_radius(btn_settings_, 8, 0);
    lv_obj_t* settings_lbl = lv_label_create(btn_settings_);
    lv_label_set_text(settings_lbl, LV_SYMBOL_SETTINGS);
    lv_obj_center(settings_lbl);
    lv_obj_add_event_cb(btn_settings_, on_settings_click, LV_EVENT_CLICKED, this);

    /* ── local info ─────────────────────────────────────────────────── */
    info_label_ = lv_label_create(screen_);
    lv_label_set_text(info_label_, "");
    lv_obj_set_style_text_color(info_label_, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(info_label_, &lv_font_montserrat_14, 0);
    lv_obj_align(info_label_, LV_ALIGN_TOP_MID, 0, 54);

    /* ── SIP URI input ──────────────────────────────────────────────── */
    lv_obj_t* ta_label = lv_label_create(screen_);
    lv_label_set_text(ta_label, "SIP URI");
    lv_obj_set_style_text_color(ta_label, lv_color_hex(0xAAAAAA), 0);
    lv_obj_align(ta_label, LV_ALIGN_TOP_MID, 0, 100);

    uri_ta_ = lv_textarea_create(screen_);
    lv_textarea_set_one_line(uri_ta_, true);
    lv_textarea_set_placeholder_text(uri_ta_, "sip:bob@192.168.1.20");
    lv_obj_set_width(uri_ta_, LV_PCT(80));
    lv_obj_align(uri_ta_, LV_ALIGN_TOP_MID, 0, 126);
    lv_obj_set_style_bg_color(uri_ta_, lv_color_hex(0x2A2A3E), 0);
    lv_obj_set_style_text_color(uri_ta_, lv_color_white(), 0);
    lv_obj_set_style_border_color(uri_ta_, lv_color_hex(0x4A4A7E), 0);

    /* ── dial buttons ───────────────────────────────────────────────── */
    lv_obj_t* btn_row = lv_obj_create(screen_);
    lv_obj_set_size(btn_row, LV_PCT(80), 60);
    lv_obj_align(btn_row, LV_ALIGN_TOP_MID, 0, 200);
    lv_obj_set_style_bg_opa(btn_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(btn_row, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    btn_call_       = make_button(btn_row, LV_SYMBOL_CALL " Call",
                                  on_call_click, this);
    btn_video_call_ = make_button(btn_row, LV_SYMBOL_VIDEO " Video Call",
                                  on_video_call_click, this);

    lv_obj_set_style_bg_color(btn_call_,       lv_color_hex(0x16213E), 0);
    lv_obj_set_style_bg_color(btn_video_call_,  lv_color_hex(0x0F3460), 0);

    /* ── incoming call panel (hidden by default) ────────────────────── */
    incoming_panel_ = lv_obj_create(screen_);
    lv_obj_set_size(incoming_panel_, LV_PCT(70), LV_SIZE_CONTENT);
    lv_obj_align(incoming_panel_, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_set_style_bg_color(incoming_panel_, lv_color_hex(0x0F3460), 0);
    lv_obj_set_style_border_color(incoming_panel_, lv_color_hex(0x3AAFA9), 0);
    lv_obj_set_style_border_width(incoming_panel_, 2, 0);
    lv_obj_set_style_radius(incoming_panel_, 12, 0);
    lv_obj_set_flex_flow(incoming_panel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(incoming_panel_, LV_FLEX_ALIGN_CENTER,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(incoming_panel_, 16, 0);
    lv_obj_set_style_pad_row(incoming_panel_, 12, 0);

    lv_obj_t* inc_title = lv_label_create(incoming_panel_);
    lv_label_set_text(inc_title, LV_SYMBOL_CALL " Incoming Call");
    lv_obj_set_style_text_font(inc_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(inc_title, lv_color_white(), 0);

    incoming_caller_ = lv_label_create(incoming_panel_);
    lv_label_set_text(incoming_caller_, "");
    lv_obj_set_style_text_color(incoming_caller_, lv_color_hex(0x3AAFA9), 0);
    lv_obj_set_style_text_font(incoming_caller_, &lv_font_montserrat_14, 0);

    lv_obj_t* btn_row2 = lv_obj_create(incoming_panel_);
    lv_obj_set_width(btn_row2, LV_PCT(100));
    lv_obj_set_height(btn_row2, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(btn_row2, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(btn_row2, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(btn_row2, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row2, LV_FLEX_ALIGN_SPACE_EVENLY,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t* btn_ans = lv_button_create(btn_row2);
    btn_answer_lbl_ = lv_label_create(btn_ans);
    lv_label_set_text(btn_answer_lbl_, LV_SYMBOL_CALL " Answer");
    lv_obj_set_style_bg_color(btn_ans, lv_color_hex(0x2ECC71), 0);
    lv_obj_add_event_cb(btn_ans, on_answer_click, LV_EVENT_CLICKED, this);

    lv_obj_t* btn_rej = lv_button_create(btn_row2);
    lv_obj_t* lbl_rej = lv_label_create(btn_rej);
    lv_label_set_text(lbl_rej, LV_SYMBOL_CLOSE " Reject");
    lv_obj_set_style_bg_color(btn_rej, lv_color_hex(0xE74C3C), 0);
    lv_obj_add_event_cb(btn_rej, on_reject_click, LV_EVENT_CLICKED, this);

    lv_obj_add_flag(incoming_panel_, LV_OBJ_FLAG_HIDDEN);

    /* ── recent calls section ──────────────────────────────────────────── */
    lv_obj_t* hist_hdr = lv_label_create(screen_);
    lv_label_set_text(hist_hdr, "Recent Calls");
    lv_obj_set_style_text_color(hist_hdr, lv_color_hex(0x888888), 0);
    lv_obj_set_style_text_font(hist_hdr, &lv_font_montserrat_14, 0);
    lv_obj_align(hist_hdr, LV_ALIGN_TOP_LEFT, 40, 274);

    history_list_ = lv_obj_create(screen_);
    lv_obj_set_size(history_list_, LV_PCT(90), 252);
    lv_obj_align(history_list_, LV_ALIGN_TOP_MID, 0, 296);
    lv_obj_set_style_bg_color(history_list_, lv_color_hex(0x111122), 0);
    lv_obj_set_style_bg_opa(history_list_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(history_list_, lv_color_hex(0x2A2A4E), 0);
    lv_obj_set_style_border_width(history_list_, 1, 0);
    lv_obj_set_style_radius(history_list_, 8, 0);
    lv_obj_set_style_pad_all(history_list_, 4, 0);
    lv_obj_set_style_pad_row(history_list_, 2, 0);
    lv_obj_set_flex_flow(history_list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(history_list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(history_list_, LV_SCROLLBAR_MODE_AUTO);
}

void ScreenIdle::destroy() {
    if (screen_) {
        lv_obj_delete(screen_);
        screen_ = nullptr;
    }
}

void ScreenIdle::setLocalInfo(const std::string& info) {
    if (info_label_) lv_label_set_text(info_label_, info.c_str());
}

void ScreenIdle::showIncoming(const std::string& callerUri, bool is_video) {
    if (!incoming_panel_) return;
    lv_label_set_text(incoming_caller_, callerUri.c_str());
    if (btn_answer_lbl_) {
        lv_label_set_text(btn_answer_lbl_,
            is_video ? LV_SYMBOL_VIDEO " Answer" : LV_SYMBOL_CALL " Answer");
    }
    lv_obj_clear_flag(incoming_panel_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(incoming_panel_);
}

void ScreenIdle::hideIncoming() {
    if (incoming_panel_) lv_obj_add_flag(incoming_panel_, LV_OBJ_FLAG_HIDDEN);
}

/* ── history click: fill URI into the dial textarea ──────────────────────── */

void ScreenIdle::on_history_click(lv_event_t* e) {
    ScreenIdle* self = (ScreenIdle*)lv_event_get_user_data(e);
    lv_obj_t*   row  = (lv_obj_t*)lv_event_get_current_target(e);
    int32_t     idx  = lv_obj_get_index(row);
    if (idx >= 0 && static_cast<size_t>(idx) < self->history_uris_.size())
        lv_textarea_set_text(self->uri_ta_, self->history_uris_[idx].c_str());
}

/* ── updateHistory ────────────────────────────────────────────────────────── */

void ScreenIdle::updateHistory(const std::vector<CallRecord>& records) {
    if (!history_list_) return;

    lv_obj_clean(history_list_);
    history_uris_.clear();

    if (records.empty()) {
        lv_obj_t* empty = lv_label_create(history_list_);
        lv_label_set_text(empty, "No recent calls");
        lv_obj_set_style_text_color(empty, lv_color_hex(0x555577), 0);
        lv_obj_set_style_text_font(empty, &lv_font_montserrat_14, 0);
        lv_obj_center(empty);
        return;
    }

    for (const auto& r : records) {
        history_uris_.push_back(r.peerUri);

        /* Row button */
        lv_obj_t* row = lv_button_create(history_list_);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x1A1A2E), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x2A2A4E), LV_STATE_PRESSED);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_all(row, 6, 0);
        lv_obj_set_style_pad_column(row, 6, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(row, on_history_click, LV_EVENT_CLICKED, this);

        /* Direction / result icon */
        const char* icon;
        lv_color_t  icon_color;
        if (r.result == CallRecord::Res::MISSED) {
            icon       = LV_SYMBOL_CLOSE;
            icon_color = lv_color_hex(0xE74C3C);
        } else if (r.direction == CallRecord::Dir::OUTGOING) {
            icon       = LV_SYMBOL_RIGHT;
            icon_color = lv_color_hex(0x3AAFA9);
        } else {
            icon       = LV_SYMBOL_LEFT;
            icon_color = lv_color_hex(0x2ECC71);
        }

        lv_obj_t* icon_lbl = lv_label_create(row);
        lv_label_set_text(icon_lbl, icon);
        lv_obj_set_style_text_color(icon_lbl, icon_color, 0);
        lv_obj_set_style_text_font(icon_lbl, &lv_font_montserrat_14, 0);
        lv_obj_set_width(icon_lbl, 22);

        /* Peer URI (truncated with ellipsis) */
        lv_obj_t* uri_lbl = lv_label_create(row);
        lv_label_set_text(uri_lbl, r.peerUri.c_str());
        lv_label_set_long_mode(uri_lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(uri_lbl, 1);
        lv_obj_set_style_text_color(uri_lbl, lv_color_white(), 0);
        lv_obj_set_style_text_font(uri_lbl, &lv_font_montserrat_14, 0);

        /* Time (HH:MM) */
        char time_buf[8];
        {
            struct tm* tm_info = std::localtime(&r.timestamp);
            std::strftime(time_buf, sizeof(time_buf), "%H:%M", tm_info);
        }
        lv_obj_t* time_lbl = lv_label_create(row);
        lv_label_set_text(time_lbl, time_buf);
        lv_obj_set_style_text_color(time_lbl, lv_color_hex(0x888888), 0);
        lv_obj_set_style_text_font(time_lbl, &lv_font_montserrat_14, 0);
        lv_obj_set_width(time_lbl, 46);

        /* Duration */
        char dur_buf[16];
        if (r.result == CallRecord::Res::CONNECTED && r.duration > 0)
            std::snprintf(dur_buf, sizeof(dur_buf), "%um%02us",
                          r.duration / 60, r.duration % 60);
        else
            std::snprintf(dur_buf, sizeof(dur_buf), "---");

        lv_obj_t* dur_lbl = lv_label_create(row);
        lv_label_set_text(dur_lbl, dur_buf);
        lv_obj_set_style_text_color(dur_lbl, lv_color_hex(0x888888), 0);
        lv_obj_set_style_text_font(dur_lbl, &lv_font_montserrat_14, 0);
        lv_obj_set_width(dur_lbl, 56);
    }
}
