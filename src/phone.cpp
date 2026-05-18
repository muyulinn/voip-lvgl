#include "phone.hpp"
#include <iostream>
#include <set>
#include <functional>
#include <thread>
#include <chrono>

#include <pjsua-lib/pjsua.h>
#include <pjmedia/tonegen.h>
#include <pjmedia-codec/vpx.h>
#include "ui/video/lvgl_vid_dev.h"

// ── MyCall ────────────────────────────────────────────────────────────────────

MyCall::MyCall(pj::Account& acc, Phone& phone, int callId)
    : pj::Call(acc, callId), phone_(phone) {}

void MyCall::onCallState(pj::OnCallStateParam& /*prm*/) {
    pj::CallInfo ci = getInfo();
    std::cout << "\n[Call] " << ci.stateText
              << "  (" << ci.remoteUri << ")\n> " << std::flush;

    phone_.onCallStateInternal(ci.state, ci.remoteUri);

    if (ci.state == PJSIP_INV_STATE_CONFIRMED) {
        // Activate video after CONFIRMED, not from onCallMediaState (which fires during
        // CONNECTING). START_TRANSMIT needs the capture window to be created, which only
        // happens after the call is fully established — calling it at CONNECTING returns
        // PJ_ENOTFOUND because setup_vid_capture hasn't run yet.
        // Compare-exchange: only addVideo() if THIS call's ID was registered.
        // A bool flag would be consumed by whichever call confirms first; a call-ID
        // check ensures the correct call gets video even when multiple calls overlap.
        int myId = static_cast<int>(getId());
        int expected = myId;
        if (phone_.pendingAnswerWithVideoCallId_.compare_exchange_strong(expected, -1)) {
            std::cout << "[Phone] CONFIRMED call " << myId << " → addVideo\n";
            phone_.addVideo();
        }
    }

    if (ci.state == PJSIP_INV_STATE_DISCONNECTED) {
        // Clear the video flag if it was for this call (e.g. disconnected before CONFIRMED).
        int myId = static_cast<int>(getId());
        int expected = myId;
        phone_.pendingAnswerWithVideoCallId_.compare_exchange_strong(expected, -1);
        phone_.onCallEnd(this);
        delete this;  // standard PJSUA2 pattern: self-delete on disconnect
    }
}

void MyCall::onCallMediaState(pj::OnCallMediaStateParam& /*prm*/) {
    connectAudio();

    bool videoNowActive = false;
    try {
        pj::CallInfo ci = getInfo();
        for (unsigned i = 0; i < ci.media.size(); ++i) {
            if (ci.media[i].type   == PJMEDIA_TYPE_VIDEO &&
                ci.media[i].status == PJSUA_CALL_MEDIA_ACTIVE) {
                videoNowActive = true;
                break;
            }
        }
    } catch (...) {}

    if (initialMediaDone_) {
        if (videoNowActive && !hadActiveVideo_) {
            // Video just became active — user-initiated or remote upgrade.
            bool userInitiated = phone_.pendingUserVideoAdd_.exchange(false);
            if (!userInitiated)
                phone_.onRemoteVideoUpgrade();
        } else if (videoNowActive && hadActiveVideo_) {
            // Video stayed active after CHANGE_DIR re-INVITE; consume flag and re-confirm.
            if (phone_.pendingUserVideoAdd_.exchange(false))
                phone_.onVideoStateInternal(true);
        }
    }

    bool prevHadActiveVideo = hadActiveVideo_;
    hadActiveVideo_   = videoNowActive;
    initialMediaDone_ = true;

    // Notify UI of video state changes (active→inactive or inactive→active).
    if (videoNowActive != prevHadActiveVideo)
        phone_.onVideoStateInternal(videoNowActive);
}

void MyCall::connectAudio() {
    pj::CallInfo ci = getInfo();
    for (unsigned i = 0; i < ci.media.size(); ++i) {
        if (ci.media[i].type   != PJMEDIA_TYPE_AUDIO) continue;
        if (ci.media[i].status != PJSUA_CALL_MEDIA_ACTIVE) continue;
        try {
            pj::AudioMedia      aud = getAudioMedia(static_cast<int>(i));
            pj::AudDevManager&  mgr = pj::Endpoint::instance().audDevManager();
            aud.startTransmit(mgr.getPlaybackDevMedia());
            mgr.getCaptureDevMedia().startTransmit(aud);
        } catch (pj::Error& e) {
            std::cerr << "[Audio] " << e.info() << "\n";
        }
    }
}

// ── MyAccount ─────────────────────────────────────────────────────────────────

void MyAccount::onIncomingCall(pj::OnIncomingCallParam& prm) {
    // Detect video in the offer SDP from the raw INVITE message body.
    // pjsua_call_get_info().media_cnt is 0 at this point (pre-negotiation).
    // An "m=video 0 ..." line means video is disabled (port=0); only treat
    // the call as video when the video m-line carries a non-zero port.
    bool hasVideo = false;
    const std::string& msg = prm.rdata.wholeMsg;
    auto pos = msg.find("\nm=video ");
    if (pos != std::string::npos) {
        size_t portStart = pos + 9;          // skip "\nm=video "
        size_t portEnd   = msg.find(' ', portStart);
        if (portEnd != std::string::npos)
            hasVideo = (msg.substr(portStart, portEnd - portStart) != "0");
    }
    phone_.onIncomingCall(prm.callId, hasVideo);
}

void MyAccount::onRegState(pj::OnRegStateParam& prm) {
    pj::AccountInfo ai = getInfo();
    std::cout << "\n[Register] "
              << (ai.regIsActive ? "Registered" : "Unregistered")
              << "  code=" << prm.code << "\n> " << std::flush;
    phone_.onRegStateInternal(ai.regIsActive, static_cast<int>(prm.code));
}

// ── Phone ─────────────────────────────────────────────────────────────────────

Phone::Phone() = default;

Phone::~Phone() {
    if (!initialized_) return;
    stopVideoPreview();
    stopLocalPreview();
    stopMicLoopback();
    {
        std::lock_guard<std::mutex> lk(mutex_);
        activeCall_  = nullptr;
        pendingCall_ = nullptr;
    }
    delete account_;
    ep_.libDestroy();
}

void Phone::init(const std::string& idUri, int port, bool nullAudio) {
    pj::EpConfig epCfg;
    epCfg.logConfig.level        = 1;
    epCfg.logConfig.consoleLevel = 0;

    ep_.libCreate();
    ep_.libInit(epCfg);

    pj::TransportConfig tCfg;
    tCfg.port = static_cast<unsigned>(port);
    ep_.transportCreate(PJSIP_TRANSPORT_UDP, tCfg);

    ep_.libStart();

    if (nullAudio) {
        ep_.audDevManager().setNullDev();
        std::cout << "[Phone] Using null audio device (no ALSA)\n";
    }

    // Register video codec factories that config_site.h omits (no PJMEDIA_HAS_VPX_CODEC /
    // PJMEDIA_HAS_OPENH264_CODEC defines), so pjsua's vid subsystem never inits them.
    // We grab pool->factory from a throwaway pjsua pool to avoid managing our own
    // caching pool.
    {
        pj_pool_t *pool = pjsua_pool_create("vidcodec_init", 512, 256);
        if (pool) {
            pjmedia_codec_vpx_vid_init(nullptr, pool->factory);
            pj_pool_release(pool);
        }
    }

    // Set codec priorities; silently skip any codec not built into this PJSIP.
    auto trySetPrio = [&](const char* id, pj_uint8_t prio) {
        try { ep_.codecSetPriority(id, prio); } catch (pj::Error&) {}
    };
    trySetPrio("opus/48000/2", 210);
    trySetPrio("PCMU/8000",    200);
    trySetPrio("PCMA/8000",    190);

    // Disable H263 video codecs — their non-standard fmtp (e.g. SQCIF=0;QCIF=1;...)
    // causes PJMEDIA_SDP_EINFMTP → PJ_EAFNOTSUP → immediate call teardown when
    // Asterisk/FreePBX places H263 first in its video offer.  Excluding H263 forces
    // negotiation onto H264/VP8/VP9 whose fmtp PJSIP parses correctly.
    auto trySetVidPrio = [&](const char* id, pj_uint8_t prio) {
        try { ep_.videoCodecSetPriority(id, prio); } catch (pj::Error&) {}
    };
    trySetVidPrio("H263-1998", 0);
    trySetVidPrio("H263P",     0);

    pj::AccountConfig aCfg;
    aCfg.idUri                   = idUri;
    aCfg.regConfig.registrarUri  = "";   // no SIP registrar — pure P2P
    // Let PJSIP auto-start both the receive (render) and transmit (capture)
    // sides when video media becomes active.  With autoTransmitOutgoing=false
    // only the decoder pipeline is created for the callee, leaving the encoder
    // NULL so START_TRANSMIT returns PJ_ENOTFOUND.  Setting true lets PJSUA
    // create the full enc+dec pipeline; our addVideo() START_TRANSMIT call is
    // then a harmless redundant call (already-running stream).
    aCfg.videoConfig.autoShowIncoming     = true;
    aCfg.videoConfig.autoTransmitOutgoing = true;
    // Pick a capture device: prefer a real V4L2 camera; fall back to the
    // built-in colorbar generator when no physical camera is available.
    {
        pj::VidDevManager& vdm = ep_.vidDevManager();
        int captureIdx = -1;
        int colorbarIdx = -1;
        for (unsigned i = 0; i < vdm.getDevCount(); ++i) {
            pj::VideoDevInfo di = vdm.getDevInfo(static_cast<int>(i));
            if (!(di.dir & PJMEDIA_DIR_CAPTURE)) continue;
            std::string name = di.name;
            bool isColorbar = (name.find("olor") != std::string::npos ||
                               name.find("test") != std::string::npos ||
                               name.find("Test") != std::string::npos);
            if (isColorbar) {
                if (colorbarIdx < 0) colorbarIdx = static_cast<int>(i);
            } else {
                if (captureIdx < 0) captureIdx = static_cast<int>(i);
            }
        }
        int chosen = (captureIdx >= 0) ? captureIdx : colorbarIdx;
        if (chosen >= 0)
            aCfg.videoConfig.defaultCaptureDevice = chosen;
    }

    // Register the frame-buffer video renderer as a PJMEDIA device.
    // Two devices are registered: "LVGL Canvas Renderer" (SLOT_REMOTE) and
    // "LVGL Local Preview" (SLOT_LOCAL).  Must happen after libStart() and
    // before account creation.
    {
        pj_status_t st = pjmedia_vid_register_factory(
            lvgl_vid_dev_factory_create, nullptr);
        if (st == PJ_SUCCESS) {
            pjmedia_vid_dev_index remoteIdx = PJMEDIA_VID_INVALID_DEV;
            pjmedia_vid_dev_index localIdx  = PJMEDIA_VID_INVALID_DEV;
            pjmedia_vid_dev_lookup("LVGL", "LVGL Canvas Renderer", &remoteIdx);
            pjmedia_vid_dev_lookup("LVGL", "LVGL Local Preview",   &localIdx);
            if (remoteIdx != PJMEDIA_VID_INVALID_DEV) {
                defaultRenderDev_ = static_cast<int>(remoteIdx);
                std::cout << "[Phone] LVGL remote renderer: device " << remoteIdx << "\n";
            } else {
                std::cout << "[Phone] LVGL remote renderer lookup failed\n";
            }
            if (localIdx != PJMEDIA_VID_INVALID_DEV) {
                localPreviewDevIdx_ = static_cast<int>(localIdx);
                lvgl_vid_dev_set_local_dev_idx(localPreviewDevIdx_);
                std::cout << "[Phone] LVGL local preview: device " << localIdx << "\n";
            } else {
                std::cout << "[Phone] LVGL local preview lookup failed\n";
            }
        } else {
            std::cout << "[Phone] LVGL video renderer register failed st=" << st << "\n";
        }
    }

    if (defaultRenderDev_ >= 0)
        aCfg.videoConfig.defaultRenderDevice = defaultRenderDev_;

    account_ = new MyAccount(*this);
    account_->create(aCfg, /*isDefault=*/true);

    initialized_ = true;
    std::cout << "[Phone] Listening on UDP port " << port << "\n";
    std::cout << "[Phone] Local ID : " << idUri << "\n";
}

void Phone::call(const std::string& destUri, bool withVideo) {
    MyCall* c;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (activeCall_) {
            std::cout << "[Phone] Already in a call — hang up first.\n";
            return;
        }
        c = new MyCall(*account_, *this);
        activeCall_ = c;
    }

    if (withVideo) {
        pendingUserVideoAdd_ = true;
    }

    pj::CallOpParam prm(true);
    prm.opt.audioCount = 1;
    // Always include video in SDP offer so PBX/Asterisk SDP answer (which adds
    // m=video even when we don't want video) doesn't create a media-count mismatch
    // that triggers PJ_EAFNOTSUP and kills the call. PJSIP won't auto-transmit
    // video unless the user explicitly runs "video add".
    prm.opt.videoCount = 1;
    try {
        c->makeCall(destUri, prm);
        if (withVideo) {
            // Register call ID after makeCall so CONFIRMED fires addVideo() for
            // this specific call (not any other call that may confirm concurrently).
            pendingAnswerWithVideoCallId_ = static_cast<int>(c->getId());
        }
        std::cout << "[Phone] Calling " << destUri
                  << (withVideo ? " [audio+video]" : " [audio]") << "\n";
    } catch (pj::Error& e) {
        std::lock_guard<std::mutex> lk(mutex_);
        activeCall_ = nullptr;
        delete c;
        std::cerr << "[Phone] Call failed: " << e.info() << "\n";
    }
}

void Phone::answer(bool withVideo) {
    MyCall* c;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (!pendingCall_) {
            std::cout << "[Phone] No incoming call to answer.\n";
            return;
        }
        c            = pendingCall_;
        activeCall_  = c;
        pendingCall_ = nullptr;
    }

    if (withVideo) {
        // Mark as user-initiated so onCallMediaState does not mistake the
        // incoming video stream for a remote upgrade request.
        // Do NOT set pendingAnswerWithVideoCallId_: on the callee side,
        // onCallMediaState fires when 200 OK is sent (before ACK / CONFIRMED),
        // so video is already active by the time CONFIRMED arrives. Calling
        // addVideo() from CONFIRMED would send a redundant re-INVITE that races
        // with the caller's own re-INVITE (SIP Glare), corrupting call state.
        pendingUserVideoAdd_ = true;
        std::cout << "[Phone] answer: video answer — video will be active via onCallMediaState\n";
    }

    pj::CallOpParam prm;
    prm.statusCode     = PJSIP_SC_OK;
    prm.opt.audioCount = 1;
    prm.opt.videoCount = 1;  // match remote SDP media count; see call() for rationale
    try {
        c->answer(prm);
        std::cout << "[Phone] Call answered"
                  << (withVideo ? " with video" : "") << ".\n";
    } catch (pj::Error& e) {
        pendingUserVideoAdd_ = false;
        std::cerr << "[Phone] Answer failed: " << e.info() << "\n";
    }
}

void Phone::hangup() {
    MyCall *ac, *pc;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        ac = activeCall_;
        pc = pendingCall_;
    }

    pj::CallOpParam prm;
    prm.statusCode = PJSIP_SC_DECLINE;
    if (ac) { try { ac->hangup(prm); } catch (...) {} }
    if (pc) { try { pc->hangup(prm); } catch (...) {} }
}

void Phone::registerSip(const std::string& registrar,
                        const std::string& username,
                        const std::string& password,
                        const std::string& realm) {
    std::string reg = (registrar.substr(0, 4) == "sip:") ? registrar : "sip:" + registrar;

    // Extract bare host (strip "sip:" and optional ":port") for the idUri domain
    std::string host = reg.substr(4);
    auto colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);

    pj::AccountConfig aCfg;
    aCfg.idUri                   = "sip:" + username + "@" + host;
    aCfg.regConfig.registrarUri  = reg;
    aCfg.regConfig.registerOnAdd = true;
    aCfg.regConfig.timeoutSec    = 300;
    aCfg.sipConfig.authCreds.push_back(
        pj::AuthCredInfo("digest", realm, username, 0, password));

    try {
        account_->modify(aCfg);
        std::cout << "[Phone] Registering to " << reg
                  << " as " << username << "...\n";
    } catch (pj::Error& e) {
        std::cerr << "[Phone] register failed: " << e.info() << "\n";
    }
}

void Phone::unregisterSip() {
    pj::AccountInfo ai;
    try { ai = account_->getInfo(); } catch (...) { return; }

    pj::AccountConfig aCfg;
    aCfg.idUri                  = ai.uri;
    aCfg.regConfig.registrarUri = "";
    try {
        account_->modify(aCfg);
        std::cout << "[Phone] Unregistering...\n";
    } catch (pj::Error& e) {
        std::cerr << "[Phone] unregister failed: " << e.info() << "\n";
    }
}

void Phone::addVideo() {
    MyCall* c;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        c = activeCall_;
    }
    if (!c) { std::cout << "[Phone] No active call.\n"; return; }

    pj::CallVidSetStreamParam vsp;
    vsp.dir = PJMEDIA_DIR_ENCODING_DECODING;

    // Find existing video m-line (present whenever videoCount=1 was used).
    // CHANGE_DIR only works on ACTIVE streams; for rejected/inactive streams use ADD
    // with the explicit medIdx so PJSIP re-negotiates that slot rather than creating
    // a second m=video line (which causes PJMEDIA_SDP_ENOFMT).
    // If no capture device is available, fall back to receive-only direction.
    try {
        pj::CallInfo ci = c->getInfo();
        int vidIdx = -1;
        bool active = false;
        for (unsigned i = 0; i < ci.media.size(); ++i) {
            if (ci.media[i].type == PJMEDIA_TYPE_VIDEO) {
                pjsua_call_media_status st = ci.media[i].status;
                // dir == NONE means the video m-line was rejected in SDP negotiation
                // (remote sent m=video 0, no codec matched). Calling vidSetStream(ADD)
                // on such a slot causes PJSIP to SIGSEGV (missing codec info).
                // status == NONE with a valid dir means the stream was accepted but
                // not yet started (autoTransmitOutgoing=false) — that case is fine.
                if (ci.media[i].dir == PJMEDIA_DIR_NONE) break;
                vidIdx = static_cast<int>(i);
                active = (st == PJSUA_CALL_MEDIA_ACTIVE);
                break;
            }
        }
        if (vidIdx < 0) {
            std::cout << "[Phone] addVideo: no video m-line (rejected in SDP negotiation).\n";
            return;
        }
        std::cout << "[Phone] addVideo: vidIdx=" << vidIdx
                  << " active=" << active
                  << " dir=" << ci.media[vidIdx].dir
                  << " status=" << ci.media[vidIdx].status << "\n";
        vsp.medIdx = vidIdx;

        if (active && ci.media[vidIdx].dir == PJMEDIA_DIR_ENCODING_DECODING) {
            // Stream is SDP-active (sendrecv). With autoTransmitOutgoing=true PJSUA
            // already started the encoder; START_TRANSMIT is a harmless re-confirm.
            try {
                c->vidSetStream(PJSUA_CALL_VID_STRM_START_TRANSMIT, vsp);
                std::cout << "[Phone] Video transmission started (send+recv).\n";
            } catch (pj::Error& e) {
                std::cerr << "[Phone] START_TRANSMIT: " << e.info() << " (recv path still active)\n";
            }
            // Notify regardless — receive path is always active when SDP is sendrecv.
            onVideoStateInternal(true);
            return;
        }

        // Stream needs re-INVITE (inactive → ADD, wrong direction → CHANGE_DIR).
        // Flag as user-initiated so onCallMediaState doesn't treat the resulting
        // media event as a remote upgrade request.
        pendingUserVideoAdd_ = true;
        auto op = active ? PJSUA_CALL_VID_STRM_CHANGE_DIR : PJSUA_CALL_VID_STRM_ADD;
        try {
            c->vidSetStream(op, vsp);
            std::cout << "[Phone] Video stream activated (send+recv).\n";
        } catch (pj::Error&) {
            vsp.dir = PJMEDIA_DIR_DECODING;
            c->vidSetStream(op, vsp);
            std::cout << "[Phone] Video stream activated (recv only — no capture device).\n";
        }
    } catch (pj::Error& e) {
        pendingUserVideoAdd_ = false;
        std::cerr << "[Phone] addVideo: " << e.info() << "\n";
    }
}

void Phone::removeVideo() {
    MyCall* c;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        c = activeCall_;
    }
    if (!c) { std::cout << "[Phone] No active call.\n"; return; }

    pj::CallVidSetStreamParam vsp;
    vsp.dir = PJMEDIA_DIR_ENCODING_DECODING;

    try {
        pj::CallInfo ci = c->getInfo();
        for (unsigned i = 0; i < ci.media.size(); ++i) {
            if (ci.media[i].type == PJMEDIA_TYPE_VIDEO &&
                ci.media[i].status == PJSUA_CALL_MEDIA_ACTIVE) {
                vsp.medIdx = static_cast<int>(i);
                c->vidSetStream(PJSUA_CALL_VID_STRM_REMOVE, vsp);
                std::cout << "[Phone] Video stream removed.\n";
                return;
            }
        }
        std::cout << "[Phone] No active video stream to remove.\n";
    } catch (pj::Error& e) {
        std::cerr << "[Phone] removeVideo: " << e.info() << "\n";
    }
}

void Phone::onRemoteVideoUpgrade() {
    pendingVideoUpgrade_ = true;
    std::cout << "\n[Video] Remote party wants to add video.\n"
              << "  'video accept' — enable video\n"
              << "  'video reject' — decline\n> " << std::flush;
    if (callback_) callback_->onVideoUpgradeRequest();
}

void Phone::acceptVideoUpgrade() {
    if (!pendingVideoUpgrade_.exchange(false)) {
        std::cout << "[Phone] No pending video upgrade request.\n";
        return;
    }
    // Stream is already SDP-negotiated (ACTIVE); start capture/render pipeline.
    addVideo();
}

void Phone::rejectVideoUpgrade() {
    if (!pendingVideoUpgrade_.exchange(false)) {
        std::cout << "[Phone] No pending video upgrade request.\n";
        return;
    }
    removeVideo();
}

void Phone::testVideo(int devId) {
    pj::VidDevManager& mgr = ep_.vidDevManager();

    if (devId < 0) {
        unsigned count = mgr.getDevCount();
        for (unsigned i = 0; i < count; ++i) {
            try {
                pj::VideoDevInfo info = mgr.getDevInfo(static_cast<int>(i));
                if (info.dir & PJMEDIA_DIR_CAPTURE) { devId = static_cast<int>(i); break; }
            } catch (...) {}
        }
    }

    if (devId < 0) {
        std::cout << "[Video] No capture device found.\n";
        return;
    }

    try {
        pj::VideoDevInfo info = mgr.getDevInfo(devId);
        std::cout << "[Video] Testing [" << devId << "] " << info.name << "\n";
    } catch (...) {}

    pj::VideoPreviewOpParam param;
    param.rendId = (defaultRenderDev_ >= 0) ? defaultRenderDev_ : PJMEDIA_VID_DEFAULT_RENDER_DEV;
    param.show   = true;
    pj::VideoPreview prev(devId);
    try {
        prev.start(param);
        std::cout << "[Video] Preview started — press Enter to stop...\n" << std::flush;
        while (std::getchar() != '\n') {}
        prev.stop();
        std::cout << "[Video] Preview stopped.\n";
    } catch (pj::Error& e) {
        std::cerr << "[Video] testVideo: " << e.info() << "\n";
    }
}

// ── Device test APIs ──────────────────────────────────────────────────────────

bool Phone::startVideoPreview(int devId) {
    if (videoPreview_) return true;
    if (isVideoActive()) return false;

    pj::VidDevManager& mgr = ep_.vidDevManager();
    unsigned count = mgr.getDevCount();

    if (devId < 0) {
        // Prefer real camera over colorbar
        for (unsigned i = 0; i < count && devId < 0; ++i) {
            pj::VideoDevInfo di = mgr.getDevInfo((int)i);
            if (!(di.dir & PJMEDIA_DIR_CAPTURE)) continue;
            std::string n = di.name;
            bool isColorbar = n.find("olor") != std::string::npos ||
                              n.find("test") != std::string::npos ||
                              n.find("Test") != std::string::npos;
            if (!isColorbar) devId = (int)i;
        }
        // Fallback to any capture device
        for (unsigned i = 0; i < count && devId < 0; ++i) {
            pj::VideoDevInfo di = mgr.getDevInfo((int)i);
            if (di.dir & PJMEDIA_DIR_CAPTURE) devId = (int)i;
        }
    }
    if (devId < 0) {
        std::cerr << "[Phone] startVideoPreview: no capture device\n";
        return false;
    }

    pj::VideoPreviewOpParam param;
    param.rendId = (defaultRenderDev_ >= 0) ? defaultRenderDev_
                                             : PJMEDIA_VID_DEFAULT_RENDER_DEV;
    param.show = PJ_TRUE;
    videoPreview_ = std::make_unique<pj::VideoPreview>(devId);
    try {
        videoPreview_->start(param);
        return true;
    } catch (pj::Error& e) {
        std::cerr << "[Phone] startVideoPreview: " << e.info() << "\n";
        videoPreview_.reset();
        return false;
    }
}

void Phone::stopVideoPreview() {
    if (!videoPreview_) return;
    try { videoPreview_->stop(); } catch (...) {}
    videoPreview_.reset();
}

bool Phone::startLocalPreview() {
    if (localPreview_) return true;

    if (localPreviewDevIdx_ < 0) {
        // LVGL Local Preview device not registered — write static colorbar
        lvgl_vid_dev_put_colorbar(LVGL_VID_SLOT_LOCAL, 320, 240);
        std::cout << "[Phone] startLocalPreview: no local preview device, using colorbar\n";
        return true;
    }

    // Find a capture device: prefer real camera, fall back to PJSIP's colorbar generator
    pj::VidDevManager& mgr = ep_.vidDevManager();
    unsigned count = mgr.getDevCount();
    int captureDevId = -1;
    int fallbackDevId = -1;
    for (unsigned i = 0; i < count; ++i) {
        try {
            pj::VideoDevInfo di = mgr.getDevInfo(static_cast<int>(i));
            if (!(di.dir & PJMEDIA_DIR_CAPTURE)) continue;
            std::string n = di.name;
            bool isColorbar = n.find("olor") != std::string::npos ||
                              n.find("test") != std::string::npos ||
                              n.find("Test") != std::string::npos;
            if (!isColorbar && captureDevId < 0)
                captureDevId = static_cast<int>(i);
            if (fallbackDevId < 0)
                fallbackDevId = static_cast<int>(i);
        } catch (...) {}
    }

    int chosen = (captureDevId >= 0) ? captureDevId : fallbackDevId;
    if (chosen < 0) {
        // No capture device at all — write static colorbar
        lvgl_vid_dev_put_colorbar(LVGL_VID_SLOT_LOCAL, 320, 240);
        std::cout << "[Phone] startLocalPreview: no capture device, using colorbar\n";
        return true;
    }

    pj::VideoPreviewOpParam param;
    param.rendId = localPreviewDevIdx_;
    param.show   = PJ_TRUE;
    localPreview_ = std::make_unique<pj::VideoPreview>(chosen);
    try {
        localPreview_->start(param);
        std::cout << "[Phone] startLocalPreview: camera " << chosen
                  << " → LVGL Local Preview device " << localPreviewDevIdx_ << "\n";
        return true;
    } catch (pj::Error& e) {
        std::cerr << "[Phone] startLocalPreview: " << e.info() << " — using colorbar\n";
        localPreview_.reset();
        lvgl_vid_dev_put_colorbar(LVGL_VID_SLOT_LOCAL, 320, 240);
        return true;
    }
}

void Phone::stopLocalPreview() {
    if (!localPreview_) return;
    try { localPreview_->stop(); } catch (...) {}
    localPreview_.reset();
}

void Phone::startMicLoopback() {
    if (micLoopbackActive_) return;
    if (hasActiveCall()) return;  // don't interfere with call audio
    try {
        pj::AudDevManager& mgr = ep_.audDevManager();
        mgr.getCaptureDevMedia().startTransmit(mgr.getPlaybackDevMedia());
        micLoopbackActive_ = true;
    } catch (pj::Error& e) {
        std::cerr << "[Phone] startMicLoopback: " << e.info() << "\n";
    }
}

void Phone::stopMicLoopback() {
    if (!micLoopbackActive_) return;
    try {
        pj::AudDevManager& mgr = ep_.audDevManager();
        mgr.getCaptureDevMedia().stopTransmit(mgr.getPlaybackDevMedia());
    } catch (...) {}
    micLoopbackActive_ = false;
}

void Phone::playSpeakerTone(std::function<void()> done_cb) {
    pj_pool_t* pool = pjsua_pool_create("spktone", 2048, 512);
    if (!pool) { if (done_cb) done_cb(); return; }

    pjmedia_port* tp = nullptr;
    pj_status_t st = pjmedia_tonegen_create(pool, 8000, 1, 80, 16, 0, &tp);
    if (st != PJ_SUCCESS || !tp) {
        pj_pool_release(pool);
        if (done_cb) done_cb();
        return;
    }

    pjmedia_tone_desc tone;
    pj_bzero(&tone, sizeof(tone));
    tone.freq1    = 1000;
    tone.on_msec  = 1500;
    tone.off_msec = 200;
    tone.volume   = 20000;
    pjmedia_tonegen_play(tp, 1, &tone, 0);

    pjsua_conf_port_id slot = PJSUA_INVALID_ID;
    st = pjsua_conf_add_port(pool, tp, &slot);
    if (st != PJ_SUCCESS || slot == PJSUA_INVALID_ID) {
        pj_pool_release(pool);
        if (done_cb) done_cb();
        return;
    }
    pjsua_conf_connect(slot, 0);  // to speaker

    std::thread([slot, pool, done_cb]() {
        pj_thread_desc td; pj_thread_t* thr;
        pj_thread_register("spktone", td, &thr);
        std::this_thread::sleep_for(std::chrono::milliseconds(1800));
        pjsua_conf_disconnect(slot, 0);
        pjsua_conf_remove_port(slot);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        pj_pool_release(pool);
        if (done_cb) done_cb();
    }).detach();
}

unsigned Phone::getMicLevel() {
    unsigned tx = 0, rx = 0;
    pjsua_conf_get_signal_level(0, &tx, &rx);
    return tx;
}

void Phone::initLight() {
    pj::EpConfig epCfg;
    epCfg.logConfig.level        = 0;
    epCfg.logConfig.consoleLevel = 4;
    ep_.libCreate();
    ep_.libInit(epCfg);
    ep_.libStart();
    initialized_ = true;
}

std::vector<Phone::DevInfo> Phone::getAudioPlaybackDevices() {
    std::vector<DevInfo> result;
    if (!initialized_) return result;
    try {
        pj::AudDevManager& mgr = ep_.audDevManager();
        unsigned count = mgr.getDevCount();
        for (unsigned i = 0; i < count; ++i) {
            try {
                pj::AudioDevInfo info = mgr.getDevInfo(static_cast<int>(i));
                if (info.outputCount > 0)
                    result.push_back({static_cast<int>(i), std::string(info.name)});
            } catch (...) {}
        }
    } catch (...) {}
    return result;
}

std::vector<Phone::DevInfo> Phone::getAudioCaptureDevices() {
    std::vector<DevInfo> result;
    if (!initialized_) return result;
    try {
        pj::AudDevManager& mgr = ep_.audDevManager();
        unsigned count = mgr.getDevCount();
        for (unsigned i = 0; i < count; ++i) {
            try {
                pj::AudioDevInfo info = mgr.getDevInfo(static_cast<int>(i));
                if (info.inputCount > 0)
                    result.push_back({static_cast<int>(i), std::string(info.name)});
            } catch (...) {}
        }
    } catch (...) {}
    return result;
}

std::vector<Phone::DevInfo> Phone::getVideoCaptureDevices() {
    std::vector<DevInfo> result;
    if (!initialized_) return result;
    try {
        pj::VidDevManager& mgr = ep_.vidDevManager();
        unsigned count = mgr.getDevCount();
        for (unsigned i = 0; i < count; ++i) {
            try {
                pj::VideoDevInfo info = mgr.getDevInfo(static_cast<int>(i));
                if (info.dir & PJMEDIA_DIR_CAPTURE) {
                    std::string name = std::string(info.driver) + ": " + std::string(info.name);
                    result.push_back({static_cast<int>(i), name});
                }
            } catch (...) {}
        }
    } catch (...) {}
    return result;
}

void Phone::setAudioPlaybackDevice(int devId) {
    if (!initialized_) return;
    try { ep_.audDevManager().setPlaybackDev(devId); } catch (...) {}
}

void Phone::setAudioCaptureDevice(int devId) {
    if (!initialized_) return;
    try { ep_.audDevManager().setCaptureDev(devId); } catch (...) {}
}

void Phone::listDevices() {
    // ── 音频设备 ──────────────────────────────────────────────────────────────
    pj::AudDevManager& aud = ep_.audDevManager();
    int capIdx = -1, playIdx = -1;
    try { capIdx  = aud.getCaptureDev();  } catch (...) {}
    try { playIdx = aud.getPlaybackDev(); } catch (...) {}

    unsigned audCount = aud.getDevCount();
    std::cout << "\n=== 音频设备 (" << audCount << ") ===\n";
    for (unsigned i = 0; i < audCount; ++i) {
        try {
            pj::AudioDevInfo info = aud.getDevInfo(static_cast<int>(i));
            std::string tags;
            if (static_cast<int>(i) == capIdx)  tags += " [采集★]";
            if (static_cast<int>(i) == playIdx) tags += " [播放★]";
            std::cout << "  [" << i << "] " << info.name
                      << "  (" << info.driver << ")"
                      << "  in=" << info.inputCount
                      << " out=" << info.outputCount
                      << tags << "\n";
        } catch (...) {}
    }

    // ── 视频设备 ──────────────────────────────────────────────────────────────
    pj::VidDevManager& vid = ep_.vidDevManager();
    unsigned vidCount = vid.getDevCount();

    // Determine which video devices are active in the current call.
    std::set<int> activeVidDevs;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (activeCall_) {
            try {
                pj::CallInfo ci = activeCall_->getInfo();
                for (auto& mi : ci.media) {
                    if (mi.type   == PJMEDIA_TYPE_VIDEO &&
                        mi.status == PJSUA_CALL_MEDIA_ACTIVE)
                        activeVidDevs.insert(1); // flag that video is active
                }
            } catch (...) {}
        }
    }
    bool hasActiveVideo = !activeVidDevs.empty();

    std::cout << "\n=== 视频设备 (" << vidCount << ") ===\n";
    for (unsigned i = 0; i < vidCount; ++i) {
        try {
            pj::VideoDevInfo info = vid.getDevInfo(static_cast<int>(i));
            std::string dir;
            if (info.dir & PJMEDIA_DIR_CAPTURE) dir += "采集";
            if (info.dir & PJMEDIA_DIR_RENDER)  dir += (dir.empty() ? "" : "/") + std::string("渲染");
            std::string tags;
            if (hasActiveVideo && (info.dir & PJMEDIA_DIR_CAPTURE)) tags += " [通话中★]";
            std::cout << "  [" << i << "] " << info.name
                      << "  (" << info.driver << ")"
                      << "  " << dir
                      << tags << "\n";
        } catch (...) {}
    }
    std::cout << "\n";
}

void Phone::printVolume() {
    pj::AudDevManager& mgr = ep_.audDevManager();
    try {
        unsigned out = mgr.getOutputVolume();
        unsigned in  = mgr.getInputVolume();
        std::cout << "[Volume] speaker=" << out << "  mic=" << in << "\n";
    } catch (pj::Error&) {
        std::cout << "[Volume] (no active audio device — volume applies on next call)\n";
    }
}

void Phone::setVolume(bool isCapture, unsigned level) {
    if (level > 100) {
        std::cout << "[Volume] Level must be 0–100.\n";
        return;
    }
    pj::AudDevManager& mgr = ep_.audDevManager();
    try {
        if (isCapture) {
            mgr.setInputVolume(level, true);
            std::cout << "[Volume] mic=" << level << "\n";
        } else {
            mgr.setOutputVolume(level, true);
            std::cout << "[Volume] speaker=" << level << "\n";
        }
    } catch (pj::Error& e) {
        std::cerr << "[Volume] " << e.info() << "\n";
    }
}

bool Phone::hasActiveCall() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return activeCall_ != nullptr;
}

bool Phone::isVideoActive() const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (!activeCall_) return false;
    try {
        pj::CallInfo ci = activeCall_->getInfo();
        for (const auto& m : ci.media)
            if (m.type == PJMEDIA_TYPE_VIDEO && m.status == PJSUA_CALL_MEDIA_ACTIVE)
                return true;
    } catch (...) {}
    return false;
}

bool Phone::hasPendingIncoming() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return pendingCall_ != nullptr;
}

std::string Phone::status() const {
    std::lock_guard<std::mutex> lk(mutex_);
    if (activeCall_) {
        try {
            pj::CallInfo ci = activeCall_->getInfo();
            return "Active: " + ci.remoteUri + "  [" + ci.stateText + "]";
        } catch (...) {}
    }
    if (pendingCall_) return "Incoming call pending — type 'answer' or 'hangup'";
    return "Idle";
}

void Phone::onIncomingCall(int callId, bool hasVideo) {
    std::lock_guard<std::mutex> lk(mutex_);
    auto* c = new MyCall(*account_, *this, callId);

    if (pendingCall_) {
        pj::CallOpParam prm;
        prm.statusCode = PJSIP_SC_BUSY_HERE;
        try { c->hangup(prm); } catch (...) {}
        delete c;
        return;
    }

    pendingCall_ = c;
    try {
        pj::CallInfo ci = c->getInfo();
        std::cout << "\n[Incoming] " << ci.remoteUri
                  << (hasVideo ? " [video]" : " [audio]") << "\n"
                  << "  'answer'  — accept\n"
                  << "  'hangup'  — reject\n> " << std::flush;
        if (callback_) callback_->onIncomingCall(ci.remoteUri, hasVideo);
    } catch (...) {}
}

void Phone::onCallEnd(MyCall* call) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (activeCall_  == call) activeCall_  = nullptr;
    if (pendingCall_ == call) pendingCall_ = nullptr;
}

void Phone::setCallback(PhoneCallback* cb) { callback_ = cb; }
void Phone::setDefaultVideoRenderDev(int devId) { defaultRenderDev_ = devId; }

void Phone::onCallStateInternal(pjsip_inv_state state, const std::string& uri) {
    if (callback_) callback_->onCallStateChanged(state, uri);
}

void Phone::onRegStateInternal(bool active, int code) {
    if (callback_) callback_->onRegistrationState(active, code);
}

void Phone::onVideoStateInternal(bool active) {
    if (callback_) callback_->onVideoStateChanged(active);
}
