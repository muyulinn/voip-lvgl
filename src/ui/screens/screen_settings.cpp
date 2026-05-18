#include "screen_settings.hpp"
#include "../app.hpp"
#include "../../phone.hpp"

/* ── event callbacks ──────────────────────────────────────────────────────── */

void ScreenSettings::on_back_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    self->app_->showIdle();  // showIdle calls stopTests()
}

void ScreenSettings::on_register_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    const char* reg  = lv_textarea_get_text(self->reg_ta_);
    const char* user = lv_textarea_get_text(self->user_ta_);
    const char* pass = lv_textarea_get_text(self->pass_ta_);
    if (reg && *reg && user && *user && pass)
        self->app_->registerSip(reg, user, pass);
}

void ScreenSettings::on_unregister_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    self->app_->unregisterSip();
}

void ScreenSettings::on_vol_out_change(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    int val = (int)lv_slider_get_value(self->slider_out_);
    self->app_->setVolume(false, (unsigned)val);
}

void ScreenSettings::on_vol_in_change(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    int val = (int)lv_slider_get_value(self->slider_in_);
    self->app_->setVolume(true, (unsigned)val);
}

void ScreenSettings::on_spk_test_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    if (self->drop_spk_ && !self->spk_dev_ids_.empty()) {
        uint16_t idx = lv_dropdown_get_selected(self->drop_spk_);
        if (idx < self->spk_dev_ids_.size())
            self->app_->phone().setAudioPlaybackDevice(self->spk_dev_ids_[idx]);
    }
    lv_obj_add_state(self->btn_spk_test_, LV_STATE_DISABLED);
    lv_label_set_text(lv_obj_get_child(self->btn_spk_test_, 0), "Playing…");
    self->speaker_done_ = false;
    self->app_->playSpeakerTone([self]() { self->speaker_done_ = true; });
}

void ScreenSettings::on_mic_test_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    if (!self->mic_testing_) {
        if (self->drop_mic_ && !self->mic_dev_ids_.empty()) {
            uint16_t idx = lv_dropdown_get_selected(self->drop_mic_);
            if (idx < self->mic_dev_ids_.size())
                self->app_->phone().setAudioCaptureDevice(self->mic_dev_ids_[idx]);
        }
        self->app_->startMicLoopback();
        self->mic_testing_ = true;
        lv_label_set_text(lv_obj_get_child(self->btn_mic_test_, 0),
                          LV_SYMBOL_STOP " Stop");
        lv_obj_set_style_bg_color(self->btn_mic_test_, lv_color_hex(0x922B21), 0);
        lv_obj_remove_flag(self->vu_bar_, LV_OBJ_FLAG_HIDDEN);
    } else {
        self->app_->stopMicLoopback();
        self->mic_testing_ = false;
        lv_label_set_text(lv_obj_get_child(self->btn_mic_test_, 0),
                          LV_SYMBOL_PLAY " Test");
        lv_obj_set_style_bg_color(self->btn_mic_test_, lv_color_hex(0x16A085), 0);
        lv_bar_set_value(self->vu_bar_, 0, LV_ANIM_OFF);
        lv_obj_add_flag(self->vu_bar_, LV_OBJ_FLAG_HIDDEN);
    }
}

void ScreenSettings::on_vid_test_click(lv_event_t* e) {
    ScreenSettings* self = (ScreenSettings*)lv_event_get_user_data(e);
    lv_obj_t* preview_cont = (lv_obj_t*)lv_obj_get_user_data(self->btn_vid_test_);
    if (!self->video_testing_) {
        int devId = -1;
        if (self->drop_vid_ && !self->vid_dev_ids_.empty()) {
            uint16_t idx = lv_dropdown_get_selected(self->drop_vid_);
            if (idx < self->vid_dev_ids_.size())
                devId = self->vid_dev_ids_[idx];
        }
        // Hide any previous error
        if (self->vid_err_lbl_) lv_obj_add_flag(self->vid_err_lbl_, LV_OBJ_FLAG_HIDDEN);
        if (!self->app_->startVideoPreview(devId)) {
            if (self->vid_err_lbl_) {
                lv_label_set_text(self->vid_err_lbl_, LV_SYMBOL_WARNING " Cannot open camera — device unavailable");
                lv_obj_remove_flag(self->vid_err_lbl_, LV_OBJ_FLAG_HIDDEN);
            }
            return;
        }
        self->video_testing_ = true;
        lv_label_set_text(lv_obj_get_child(self->btn_vid_test_, 0),
                          LV_SYMBOL_STOP " Stop");
        lv_obj_set_style_bg_color(self->btn_vid_test_, lv_color_hex(0x922B21), 0);
        if (preview_cont) lv_obj_remove_flag(preview_cont, LV_OBJ_FLAG_HIDDEN);
        self->video_preview_.setVisible(true);
    } else {
        self->app_->stopVideoPreview();
        self->video_testing_ = false;
        lv_label_set_text(lv_obj_get_child(self->btn_vid_test_, 0),
                          LV_SYMBOL_PLAY " Test");
        lv_obj_set_style_bg_color(self->btn_vid_test_, lv_color_hex(0x16A085), 0);
        if (preview_cont) lv_obj_add_flag(preview_cont, LV_OBJ_FLAG_HIDDEN);
        self->video_preview_.setVisible(false);
    }
}

/* ── helpers ──────────────────────────────────────────────────────────────── */

static std::string build_options(const std::vector<int>& ids,
                                  const std::vector<Phone::DevInfo>& devs) {
    if (devs.empty()) return "(none)";
    std::string s;
    for (auto& d : devs) {
        if (!s.empty()) s += '\n';
        // Truncate long names to keep the dropdown readable
        std::string name = d.name;
        if (name.size() > 32) name = name.substr(0, 29) + "...";
        s += name;
        (void)ids;
    }
    return s;
}

// 3-column row: [label 80px] [dropdown flex] [button 80px]
// Returns {dropdown, button}.
static std::pair<lv_obj_t*, lv_obj_t*>
make_device_test_row(lv_obj_t* parent, const char* label_text,
                     const char* btn_label, const char* options,
                     lv_event_cb_t cb, void* user_data) {
    lv_obj_t* row = lv_obj_create(parent);
    lv_obj_set_width(row, LV_PCT(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);

    lv_obj_t* lbl = lv_label_create(row);
    lv_label_set_text(lbl, label_text);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xAAAAAA), 0);
    lv_obj_set_width(lbl, 80);

    lv_obj_t* dd = lv_dropdown_create(row);
    lv_dropdown_set_options(dd, options);
    lv_obj_set_flex_grow(dd, 1);
    lv_obj_set_style_bg_color(dd, lv_color_hex(0x2A2A3E), 0);
    lv_obj_set_style_text_color(dd, lv_color_white(), 0);
    lv_obj_set_style_border_color(dd, lv_color_hex(0x4A4A7E), 0);
    lv_obj_t* dd_list = lv_dropdown_get_list(dd);
    lv_obj_set_style_bg_color(dd_list, lv_color_hex(0x2A2A3E), 0);
    lv_obj_set_style_text_color(dd_list, lv_color_white(), 0);

    lv_obj_t* btn = lv_button_create(row);
    lv_obj_set_width(btn, 80);
    lv_obj_t* blbl = lv_label_create(btn);
    lv_label_set_text(blbl, btn_label);
    lv_obj_center(blbl);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x16A085), 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    return {dd, btn};
}

static lv_obj_t* section_label(lv_obj_t* parent, const char* text) {
    lv_obj_t* lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0x3AAFA9), 0);
    return lbl;
}

static lv_obj_t* make_ta(lv_obj_t* parent, const char* placeholder,
                          bool is_password = false) {
    lv_obj_t* ta = lv_textarea_create(parent);
    lv_obj_set_width(ta, LV_PCT(100));
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0x2A2A3E), 0);
    lv_obj_set_style_text_color(ta, lv_color_white(), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(0x4A4A7E), 0);
    if (is_password) lv_textarea_set_password_mode(ta, true);
    return ta;
}


/* ── create / destroy ─────────────────────────────────────────────────────── */

void ScreenSettings::create(App* app) {
    app_    = app;
    screen_ = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen_, lv_color_hex(0x1A1A2E), 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    /* Scroll container */
    lv_obj_t* cont = lv_obj_create(screen_);
    lv_obj_set_size(cont, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_START,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(cont, 20, 0);
    lv_obj_set_style_pad_row(cont, 10, 0);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);

    /* ── Back button ─────────────────────────────────────────────────── */
    lv_obj_t* btn_back = lv_button_create(cont);
    lv_obj_set_width(btn_back, 100);
    lv_obj_t* back_lbl = lv_label_create(btn_back);
    lv_label_set_text(back_lbl, LV_SYMBOL_LEFT " Back");
    lv_obj_center(back_lbl);
    lv_obj_set_style_bg_color(btn_back, lv_color_hex(0x2C3E50), 0);
    lv_obj_add_event_cb(btn_back, on_back_click, LV_EVENT_CLICKED, this);

    /* ── SIP Registration ────────────────────────────────────────────── */
    section_label(cont, "SIP Registration");

    reg_ta_  = make_ta(cont, "sip:192.168.1.1  (registrar)");
    user_ta_ = make_ta(cont, "username");
    pass_ta_ = make_ta(cont, "password", true);

    lv_obj_t* reg_btns = lv_obj_create(cont);
    lv_obj_set_width(reg_btns, LV_PCT(100));
    lv_obj_set_height(reg_btns, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(reg_btns, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(reg_btns, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(reg_btns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(reg_btns, LV_FLEX_ALIGN_START,
                           LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(reg_btns, 12, 0);

    btn_register_ = lv_button_create(reg_btns);
    lv_obj_t* lbl_reg = lv_label_create(btn_register_);
    lv_label_set_text(lbl_reg, "Register");
    lv_obj_set_style_bg_color(btn_register_, lv_color_hex(0x16A085), 0);
    lv_obj_add_event_cb(btn_register_, on_register_click, LV_EVENT_CLICKED, this);

    btn_unreg_ = lv_button_create(reg_btns);
    lv_obj_t* lbl_unreg = lv_label_create(btn_unreg_);
    lv_label_set_text(lbl_unreg, "Unregister");
    lv_obj_set_style_bg_color(btn_unreg_, lv_color_hex(0x922B21), 0);
    lv_obj_add_event_cb(btn_unreg_, on_unregister_click, LV_EVENT_CLICKED, this);

    reg_status_ = lv_label_create(cont);
    lv_label_set_text(reg_status_, "Status: not registered");
    lv_obj_set_style_text_color(reg_status_, lv_color_hex(0x888888), 0);

    /* ── Volume ──────────────────────────────────────────────────────── */
    section_label(cont, "Volume");

    lv_obj_t* out_lbl = lv_label_create(cont);
    lv_label_set_text(out_lbl, "Speaker");
    lv_obj_set_style_text_color(out_lbl, lv_color_hex(0xAAAAAA), 0);

    slider_out_ = lv_slider_create(cont);
    lv_obj_set_width(slider_out_, LV_PCT(90));
    lv_slider_set_range(slider_out_, 0, 100);
    lv_slider_set_value(slider_out_, 80, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider_out_, on_vol_out_change, LV_EVENT_VALUE_CHANGED, this);

    lv_obj_t* in_lbl = lv_label_create(cont);
    lv_label_set_text(in_lbl, "Microphone");
    lv_obj_set_style_text_color(in_lbl, lv_color_hex(0xAAAAAA), 0);

    slider_in_ = lv_slider_create(cont);
    lv_obj_set_width(slider_in_, LV_PCT(90));
    lv_slider_set_range(slider_in_, 0, 100);
    lv_slider_set_value(slider_in_, 80, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider_in_, on_vol_in_change, LV_EVENT_VALUE_CHANGED, this);

    /* ── Device Test ─────────────────────────────────────────────────── */
    section_label(cont, "Device Test");

    // Build device lists once at creation time
    auto spk_devs = app->phone().getAudioPlaybackDevices();
    auto mic_devs = app->phone().getAudioCaptureDevices();
    auto vid_devs = app->phone().getVideoCaptureDevices();
    for (auto& d : spk_devs) spk_dev_ids_.push_back(d.id);
    for (auto& d : mic_devs) mic_dev_ids_.push_back(d.id);
    for (auto& d : vid_devs) vid_dev_ids_.push_back(d.id);

    // Speaker row: [Speaker] [playback device dropdown] [Test]
    {
        auto [dd, btn] = make_device_test_row(cont,
            LV_SYMBOL_AUDIO " Spk",
            LV_SYMBOL_PLAY " Test",
            build_options(spk_dev_ids_, spk_devs).c_str(),
            on_spk_test_click, this);
        drop_spk_    = dd;
        btn_spk_test_ = btn;
    }

    // Microphone row: [Mic] [capture device dropdown] [Test]
    {
        auto [dd, btn] = make_device_test_row(cont,
            LV_SYMBOL_MUTE " Mic",
            LV_SYMBOL_PLAY " Test",
            build_options(mic_dev_ids_, mic_devs).c_str(),
            on_mic_test_click, this);
        drop_mic_    = dd;
        btn_mic_test_ = btn;
    }

    // VU bar (hidden until mic test starts)
    vu_bar_ = lv_bar_create(cont);
    lv_obj_set_width(vu_bar_, LV_PCT(90));
    lv_obj_set_height(vu_bar_, 12);
    lv_bar_set_range(vu_bar_, 0, 255);
    lv_bar_set_value(vu_bar_, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(vu_bar_, lv_color_hex(0x2A2A3E), 0);
    lv_obj_set_style_bg_color(vu_bar_, lv_color_hex(0x3AAFA9),
                               LV_PART_INDICATOR);
    lv_obj_add_flag(vu_bar_, LV_OBJ_FLAG_HIDDEN);

    // Camera row: [Camera] [video capture device dropdown] [Test]
    {
        auto [dd, btn] = make_device_test_row(cont,
            LV_SYMBOL_IMAGE " Cam",
            LV_SYMBOL_PLAY " Test",
            build_options(vid_dev_ids_, vid_devs).c_str(),
            on_vid_test_click, this);
        drop_vid_    = dd;
        btn_vid_test_ = btn;
    }

    // Error label (hidden until a preview failure occurs)
    vid_err_lbl_ = lv_label_create(cont);
    lv_label_set_text(vid_err_lbl_, "");
    lv_obj_set_style_text_color(vid_err_lbl_, lv_color_hex(0xE74C3C), 0);
    lv_obj_set_style_text_font(vid_err_lbl_, &lv_font_montserrat_16, 0);
    lv_obj_add_flag(vid_err_lbl_, LV_OBJ_FLAG_HIDDEN);

    // Camera preview canvas (hidden until video test starts)
    lv_obj_t* preview_cont = lv_obj_create(cont);
    lv_obj_set_width(preview_cont, LV_PCT(100));
    lv_obj_set_height(preview_cont, 240);
    lv_obj_set_style_bg_color(preview_cont, lv_color_hex(0x0D0D1A), 0);
    lv_obj_set_style_border_color(preview_cont, lv_color_hex(0x3AAFA9), 0);
    lv_obj_set_style_border_width(preview_cont, 1, 0);
    lv_obj_set_style_pad_all(preview_cont, 0, 0);
    lv_obj_add_flag(preview_cont, LV_OBJ_FLAG_HIDDEN);

    video_preview_.create(preview_cont);
    video_preview_.setVisible(false);
    lv_obj_set_user_data(btn_vid_test_, preview_cont);
}

void ScreenSettings::destroy() {
    if (screen_) {
        video_preview_.destroy();
        lv_obj_delete(screen_);
        screen_ = nullptr;
    }
}

/* ── periodic tick (called from App main loop) ────────────────────────────── */

void ScreenSettings::tick(Phone& phone) {
    // Re-enable speaker button when tone finishes
    if (speaker_done_.exchange(false)) {
        lv_obj_clear_state(btn_spk_test_, LV_STATE_DISABLED);
        lv_label_set_text(lv_obj_get_child(btn_spk_test_, 0),
                          LV_SYMBOL_PLAY " Test");
    }

    // Update mic VU bar
    if (mic_testing_) {
        unsigned level = phone.getMicLevel();
        lv_bar_set_value(vu_bar_, (int)level, LV_ANIM_OFF);
    }

    // Tick camera preview canvas
    if (video_testing_) {
        video_preview_.tick();
    }
}

/* ── stop all tests ───────────────────────────────────────────────────────── */

void ScreenSettings::stopTests(App& app) {
    if (mic_testing_) {
        app.stopMicLoopback();
        mic_testing_ = false;
        if (btn_mic_test_) {
            lv_label_set_text(lv_obj_get_child(btn_mic_test_, 0),
                              LV_SYMBOL_PLAY " Test");
            lv_obj_set_style_bg_color(btn_mic_test_, lv_color_hex(0x16A085), 0);
        }
        if (vu_bar_) {
            lv_bar_set_value(vu_bar_, 0, LV_ANIM_OFF);
            lv_obj_add_flag(vu_bar_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (vid_err_lbl_) lv_obj_add_flag(vid_err_lbl_, LV_OBJ_FLAG_HIDDEN);
    if (video_testing_) {
        app.stopVideoPreview();
        video_testing_ = false;
        if (btn_vid_test_) {
            lv_label_set_text(lv_obj_get_child(btn_vid_test_, 0),
                              LV_SYMBOL_PLAY " Test");
            lv_obj_set_style_bg_color(btn_vid_test_, lv_color_hex(0x16A085), 0);
            // Hide preview container
            lv_obj_t* preview_cont = (lv_obj_t*)lv_obj_get_user_data(btn_vid_test_);
            if (preview_cont) lv_obj_add_flag(preview_cont, LV_OBJ_FLAG_HIDDEN);
        }
        video_preview_.setVisible(false);
    }
    // Re-enable speaker button in case it was left disabled
    if (btn_spk_test_) {
        lv_obj_clear_state(btn_spk_test_, LV_STATE_DISABLED);
        lv_label_set_text(lv_obj_get_child(btn_spk_test_, 0),
                          LV_SYMBOL_PLAY " Test");
    }
    speaker_done_ = false;
}

/* ── registration helpers ─────────────────────────────────────────────────── */

void ScreenSettings::prefill(const std::string& reg, const std::string& user,
                              const std::string& pass) {
    if (reg_ta_  && !reg.empty())  lv_textarea_set_text(reg_ta_,  reg.c_str());
    if (user_ta_ && !user.empty()) lv_textarea_set_text(user_ta_, user.c_str());
    if (pass_ta_ && !pass.empty()) lv_textarea_set_text(pass_ta_, pass.c_str());
}

void ScreenSettings::setRegistered(bool reg, const std::string& registrar) {
    if (!reg_status_) return;
    if (reg) {
        std::string msg = "Status: registered";
        if (!registrar.empty()) msg += " @ " + registrar;
        lv_label_set_text(reg_status_, msg.c_str());
        lv_obj_set_style_text_color(reg_status_, lv_color_hex(0x2ECC71), 0);
    } else {
        lv_label_set_text(reg_status_, "Status: not registered");
        lv_obj_set_style_text_color(reg_status_, lv_color_hex(0x888888), 0);
    }
}
