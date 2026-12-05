// When the state goes to the cloud, free of Arduino: it also builds on a PC (tests/settings_test.cpp).
//   - a tab that opens gets the state right away (only that tab);
//   - with a tab open: at every change (relays, sensor, configuration), at most once every
//     CHANGE_MS, and every PERIOD_MS regardless (the temperature and the rest of the JSON go at
//     that pace);
//   - with no tab open, nothing;
//   - a send refused by the SDK (queue full, quota): again in RETRY_MS. The state is absolute:
//     what goes out is always the current one, never a queue of old ones.
#pragma once

#include <stdint.h>

class CloudSchedule {
public:
    static const uint32_t PERIOD_MS = 5000;
    static const uint32_t CHANGE_MS = 300;
    static const uint32_t RETRY_MS = 1000;
    static const uint8_t NEW_MAX = 4;
    static const uint16_t ALL = 0;  // DEVUI_ALL
    static const int32_t NONE = -1;

    // OFFLINE: the tabs that remain come back as SESSION_OPEN on reconnection
    void offline() {
        sessions_ = 0;
        new_n_ = 0;
        all_ = false;
    }

    void session_opened(uint16_t s) {
        sessions_++;
        if (new_n_ < NEW_MAX) {
            new_[new_n_++] = s;
        } else {
            all_ = true;  // many at once: send to all
        }
    }

    void session_closed(uint16_t s) {
        if (sessions_ > 0) sessions_--;
        forget_new(s);
    }

    // TX_READY: the SDK queue has room again; the refused send goes now, without waiting RETRY_MS
    void ready() { failed_ = false; }

    uint16_t sessions() const { return sessions_; }

    // Who gets the state now: NONE, ALL or a session number.
    int32_t decide(uint32_t now, uint32_t signature) const {
        if (sessions_ == 0 && new_n_ == 0) return NONE;
        if (failed_ && now - tried_at_ < RETRY_MS) return NONE;
        if (all_) return ALL;
        if (new_n_ > 0) return new_[0];
        if (signature != signature_ && now - sent_at_ >= CHANGE_MS) return ALL;
        if (now - sent_at_ >= PERIOD_MS) return ALL;
        return NONE;
    }

    // The outcome of the send that decide() asked for.
    void sent(uint32_t now, int32_t target, uint32_t signature, bool ok) {
        tried_at_ = now;
        failed_ = !ok;
        if (!ok) return;
        // the only open tab got it: that counts as sent to all
        if (target == ALL || (sessions_ <= 1 && new_n_ <= 1)) {
            sent_at_ = now;
            signature_ = signature;
            all_ = false;
            new_n_ = 0;  // the new ones got it too
        } else {
            forget_new((uint16_t)target);
        }
    }

private:
    uint16_t sessions_ = 0;
    uint16_t new_[NEW_MAX] = {};
    uint8_t new_n_ = 0;
    bool all_ = false;
    bool failed_ = false;
    uint32_t sent_at_ = 0;
    uint32_t tried_at_ = 0;
    uint32_t signature_ = 0;

    void forget_new(uint16_t s) {
        for (uint8_t i = 0; i < new_n_; i++) {
            if (new_[i] == s) {
                new_[i] = new_[--new_n_];
                return;
            }
        }
    }
};

// 32-bit FNV-1a, for the signature of the part of the state that changes slowly.
inline uint32_t fnv1a(uint32_t h, const void* data, unsigned n) {
    const uint8_t* p = (const uint8_t*)data;
    for (unsigned i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}
static const uint32_t FNV1A_INIT = 2166136261u;
