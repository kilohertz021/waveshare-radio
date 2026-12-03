#pragma once
#include <stdint.h>

struct MotionGate {
    bool seeded = false, armed = false;
    float px = 0, py = 0, pz = 1;
    float bx = 0, by = 0, bz = 1;
    uint32_t quietAt = 0;
    uint8_t confirmations = 0;
    constexpr void Reset() { seeded = false; armed = false; confirmations = 0; }
    constexpr bool Sample(float x, float y, float z, uint32_t now) {
        const float norm2 = x*x + y*y + z*z;
        if (!(norm2 >= .16f && norm2 <= 6.25f)) { Reset(); return false; }
        if (!seeded) {
            px = bx = x; py = by = y; pz = bz = z;
            quietAt = now; seeded = true; return false;
        }
        const float dx = x-px, dy = y-py, dz = z-pz;
        const bool quiet = dx*dx + dy*dy + dz*dz < .001225f; // 0.035 g
        px = x; py = y; pz = z;
        if (!armed) {
            if (!quiet) quietAt = now;
            if (uint32_t(now-quietAt) < 2000) return false;
            bx = x; by = y; bz = z; armed = true; confirmations = 0;
            return false;
        }
        const float ax = x-bx, ay = y-by, az = z-bz;
        const bool moved = ax*ax + ay*ay + az*az > .0324f || norm2 < .7744f || norm2 > 1.2544f;
        if (moved) {
            if (++confirmations >= 2) {
                armed = false; confirmations = 0; quietAt = now; return true;
            }
        } else {
            confirmations = 0;
            if (quiet) { bx += (x-bx)*.02f; by += (y-by)*.02f; bz += (z-bz)*.02f; }
        }
        return false;
    }
};
