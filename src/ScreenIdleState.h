#pragma once
#include <stdint.h>

struct ScreenIdleState {
    static constexpr uint32_t IDLE_MS = 45000;
    static constexpr uint32_t FADE_MS = 2000;
    uint32_t activityAt = 0;
    uint8_t brightness = 40;
    bool consumeTouch = false;
    bool heldAwake = false;

    constexpr bool Dimming(uint32_t now) const {
        return !heldAwake && uint32_t(now - activityAt) >= IDLE_MS;
    }
    constexpr uint8_t Level(uint32_t now) const {
        const uint32_t elapsed = uint32_t(now - activityAt);
        if (heldAwake || elapsed < IDLE_MS) return brightness;
        if (elapsed >= IDLE_MS + FADE_MS) return 0;
        return uint32_t(brightness) * (IDLE_MS + FADE_MS - elapsed) / FADE_MS;
    }
    constexpr void Wake(uint32_t now) { activityAt = now; }
    // A waking contact, including a long drag, is consumed until release.
    constexpr bool Touch(bool pressed, uint32_t now) {
        if (pressed) {
            if (Dimming(now)) consumeTouch = true;
            activityAt = now;
            return !consumeTouch;
        }
        if (consumeTouch) { consumeTouch = false; activityAt = now; }
        return false;
    }
};
