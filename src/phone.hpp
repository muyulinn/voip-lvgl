#pragma once

#include <pjsua2.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

class Phone;

// ── PhoneCallback ─────────────────────────────────────────────────────────────
// Implement this to receive events from Phone on any thread (PJSIP internal).
// Implementations must be thread-safe and non-blocking (push to a queue).
class PhoneCallback {
public:
    virtual ~PhoneCallback() = default;
    virtual void onCallStateChanged(pjsip_inv_state state,
                                    const std::string& remoteUri) = 0;
    // hasVideo: true if the incoming offer contains a video m-line
    virtual void onIncomingCall(const std::string& callerUri, bool hasVideo) = 0;
    virtual void onRegistrationState(bool registered, int code) = 0;
    virtual void onVideoUpgradeRequest() {}
    virtual void onVideoStateChanged(bool active) {}
};

// ── Call ──────────────────────────────────────────────────────────────────────
// Represents one SIP call. Self-deletes on DISCONNECTED (PJSUA2 pattern).
class MyCall : public pj::Call {
public:
    MyCall(pj::Account& acc, Phone& phone, int callId = PJSUA_INVALID_ID);

    void onCallState(pj::OnCallStateParam& prm) override;
    void onCallMediaState(pj::OnCallMediaStateParam& prm) override;

private:
    Phone& phone_;
    bool initialMediaDone_ = false;
    bool hadActiveVideo_   = false;
    void connectAudio();
};

// ── Account ───────────────────────────────────────────────────────────────────
class MyAccount : public pj::Account {
public:
    explicit MyAccount(Phone& phone) : phone_(phone) {}
    void onIncomingCall(pj::OnIncomingCallParam& prm) override;
    void onRegState(pj::OnRegStateParam& prm) override;

private:
    Phone& phone_;
};

// ── Phone ─────────────────────────────────────────────────────────────────────
class Phone {
public:
    struct DevInfo { int id; std::string name; };

    Phone();
    ~Phone();

    // Initialize endpoint and local SIP account (no registrar for P2P).
    // idUri example: "sip:alice@192.168.1.10"
    // nullAudio: use PJSUA2 null audio device (no ALSA, saves CPU for video testing)
    void init(const std::string& idUri, int port = 5060, bool nullAudio = false);

    // Lightweight init: start PJSUA2 without transport or account.
    // Sufficient for listDevices(); call instead of init() when only querying hardware.
    void initLight();

    // Dial a SIP URI.  withVideo=true negotiates a video stream initially.
    void call(const std::string& destUri, bool withVideo = true);

    // Answer the pending incoming call.
    void answer(bool withVideo = false);

    // Hang up any active or pending call.
    void hangup();

    // Register to a SIP PBX / exchange.
    void registerSip(const std::string& registrar,
                     const std::string& username,
                     const std::string& password,
                     const std::string& realm = "*");

    // Send de-REGISTER (Expires: 0) and clear registration config.
    void unregisterSip();

    // Add / remove video on an already-connected call (kept for CLI & internal use).
    void addVideo();
    void removeVideo();

    // Accept or reject a remote-initiated video upgrade request.
    void acceptVideoUpgrade();
    void rejectVideoUpgrade();

    // Open a local camera preview window (blocking, CLI test command).
    void testVideo(int devId = -1);

    // Non-blocking camera preview for the settings screen.
    // Feeds frames into SLOT_REMOTE; caller ticks VideoCanvas to display them.
    bool startVideoPreview(int devId = -1);
    void stopVideoPreview();
    bool isVideoPreviewActive() const { return videoPreview_ != nullptr; }

    // Local preview for in-call use: feeds camera frames into SLOT_LOCAL.
    // If no camera is available, writes a static colorbar into SLOT_LOCAL.
    bool startLocalPreview();
    void stopLocalPreview();

    // Mic→speaker loopback (for settings mic test).
    void startMicLoopback();
    void stopMicLoopback();
    bool isMicLoopbackActive() const { return micLoopbackActive_; }

    // Play a short 1 kHz test tone through the speaker (auto-stops after ~1.5 s).
    void playSpeakerTone(std::function<void()> done_cb = nullptr);

    // Current microphone signal level 0-255 (polls PJSUA conf bridge).
    unsigned getMicLevel();

    // Enumerate devices for UI selection.
    std::vector<DevInfo> getAudioPlaybackDevices();
    std::vector<DevInfo> getAudioCaptureDevices();
    std::vector<DevInfo> getVideoCaptureDevices();

    void setAudioPlaybackDevice(int devId);
    void setAudioCaptureDevice(int devId);

    void listDevices();
    void printVolume();
    void setVolume(bool isCapture, unsigned level);

    bool hasActiveCall() const;
    bool hasPendingIncoming() const;
    bool isVideoActive() const;
    std::string status() const;

    // Set callback receiver (optional; must outlive Phone).
    void setCallback(PhoneCallback* cb);

    void setDefaultVideoRenderDev(int devId);

    // Called by MyAccount / MyCall internals — must be public.
    void onIncomingCall(int callId, bool hasVideo);
    void onCallEnd(MyCall* call);
    void onRemoteVideoUpgrade();
    void onCallStateInternal(pjsip_inv_state state, const std::string& uri);
    void onRegStateInternal(bool active, int code);
    void onVideoStateInternal(bool active);

    std::atomic<bool> pendingUserVideoAdd_{false};
    std::atomic<bool> pendingVideoUpgrade_{false};
    std::atomic<int>  pendingAnswerWithVideoCallId_{-1};

private:
    pj::Endpoint    ep_;
    MyAccount*      account_              = nullptr;
    MyCall*         activeCall_           = nullptr;
    MyCall*         pendingCall_          = nullptr;
    mutable std::mutex mutex_;
    bool            initialized_          = false;
    PhoneCallback*  callback_             = nullptr;
    int             defaultRenderDev_     = -1;
    int             localPreviewDevIdx_   = -1;   /* "LVGL Local Preview" device index */

    std::unique_ptr<pj::VideoPreview> videoPreview_;
    std::unique_ptr<pj::VideoPreview> localPreview_;
    bool            micLoopbackActive_    = false;
};
