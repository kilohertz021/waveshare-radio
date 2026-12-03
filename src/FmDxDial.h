#pragma once
#include <stdint.h>

// Angles are tenths of a degree, clockwise in display coordinates (Y down).
// Relative movement avoids jumping to an absolute frequency on first contact.
struct FmDxDial {
    static constexpr int32_t MIN_KHZ = 65000;
    static constexpr int32_t MAX_KHZ = 108000;
    static constexpr int STEP_KHZ = 100;
    static constexpr int ANGLE_PER_STEP = 20; // Two degrees per 0.1 MHz.
    int32_t frequencyKhz = 87700;
    int previousAngle = 0;
    int remainder = 0;
    bool anchored = false;

    static constexpr bool IsRim(int x, int y) {
        const int dx = x - 180, dy = y - 180;
        return dx * dx + dy * dy >= 142 * 142;
    }
    static constexpr int Delta(int angle, int previous) {
        int delta = angle - previous;
        if (delta > 1800) delta -= 3600;
        else if (delta < -1800) delta += 3600;
        return delta;
    }
    constexpr void Begin(int angle, int32_t frequency) {
        frequencyKhz = frequency < MIN_KHZ ? MIN_KHZ : frequency > MAX_KHZ ? MAX_KHZ : frequency;
        previousAngle = angle; remainder = 0; anchored = true;
    }
    constexpr void Rebase() { anchored = false; remainder = 0; }
    constexpr bool Move(int angle) {
        if (!anchored) { previousAngle = angle; anchored = true; return false; }
        const int delta = Delta(angle, previousAngle);
        previousAngle = angle;
        // Reject a discontinuity (lost touch / a point on the opposite side).
        if (delta > 600 || delta < -600) { remainder = 0; return false; }
        remainder += delta;
        const int steps = remainder / ANGLE_PER_STEP;
        remainder %= ANGLE_PER_STEP;
        const int32_t old = frequencyKhz;
        // If another client selected an off-grid frequency, the first step
        // reaches the next 100kHz channel in the chosen direction.
        if (steps > 0) frequencyKhz = (frequencyKhz / STEP_KHZ + steps) * STEP_KHZ;
        else if (steps < 0)
            frequencyKhz = ((frequencyKhz + STEP_KHZ - 1) / STEP_KHZ + steps) * STEP_KHZ;
        if (frequencyKhz > MAX_KHZ) { frequencyKhz = MAX_KHZ; remainder = 0; }
        if (frequencyKhz < MIN_KHZ) { frequencyKhz = MIN_KHZ; remainder = 0; }
        return frequencyKhz != old;
    }
};
