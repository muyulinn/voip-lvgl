#pragma once

#include <pjsua2.hpp>
#include <functional>
#include <mutex>
#include <queue>
#include <string>

// Events produced by PJSIP threads and consumed by the LVGL main loop.
struct PhoneEvent {
    enum class Type {
        CALL_STATE,
        INCOMING_CALL,
        REG_STATE,
    };

    Type             type;
    pjsip_inv_state  callState   = PJSIP_INV_STATE_NULL;
    std::string      uri;
    bool             regActive   = false;
    int              regCode     = 0;
    bool             hasVideo    = false;   /* INCOMING_CALL: offer contains video */
};

class EventQueue {
public:
    void push(PhoneEvent ev) {
        std::lock_guard<std::mutex> lk(mutex_);
        queue_.push(std::move(ev));
    }

    // Drain all pending events; handler is called outside the lock.
    template<typename F>
    void drain(F&& handler) {
        for (;;) {
            PhoneEvent ev;
            {
                std::lock_guard<std::mutex> lk(mutex_);
                if (queue_.empty()) break;
                ev = std::move(queue_.front());
                queue_.pop();
            }
            handler(ev);
        }
    }

private:
    std::queue<PhoneEvent> queue_;
    std::mutex             mutex_;
};
