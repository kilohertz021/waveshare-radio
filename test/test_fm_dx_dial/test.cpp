#include "FmDxDial.h"

constexpr bool TestClockwise() {
    FmDxDial d; d.Begin(-900, 87700);
    d.Move(-880); return d.frequencyKhz == 87800;
}
constexpr bool TestCounterclockwise() {
    FmDxDial d; d.Begin(0, 87700);
    d.Move(-20); return d.frequencyKhz == 87600;
}
constexpr bool TestWrap(bool clockwise) {
    FmDxDial d; d.Begin(clockwise ? 1790 : -1790, 87700);
    d.Move(clockwise ? -1790 : 1790);
    return d.frequencyKhz == (clockwise ? 87800 : 87600);
}
constexpr bool TestJitterAndFineMovement() {
    FmDxDial d; d.Begin(0, 87700);
    d.Move(4); d.Move(-4); d.Move(0);
    if (d.frequencyKhz != 87700) return false;
    d.Move(5); d.Move(10); if (d.frequencyKhz != 87700) return false;
    d.Move(20); return d.frequencyKhz == 87800;
}
constexpr bool TestLimitsAndReverse() {
    FmDxDial d; d.Begin(0, 108000);
    d.Move(100); if (d.frequencyKhz != 108000) return false;
    d.Move(80); if (d.frequencyKhz != 107900) return false;
    d.Begin(0, 65000); d.Move(-100);
    return d.frequencyKhz == 65000;
}
constexpr bool TestRecontact() {
    FmDxDial d; d.Begin(0, 87700); d.Rebase();
    d.Move(1600); if (d.frequencyKhz != 87700) return false;
    d.Move(1620); return d.frequencyKhz == 87800;
}
constexpr bool TestOffGrid() {
    FmDxDial d; d.Begin(0, 87750); d.Move(20);
    if (d.frequencyKhz != 87800) return false;
    d.Begin(0, 87750); d.Move(-20); return d.frequencyKhz == 87700;
}
constexpr bool TestJump() {
    FmDxDial d; d.Begin(0, 87700); d.Move(1000);
    return d.frequencyKhz == 87700;
}
static_assert(TestClockwise(), "clockwise increases frequency");
static_assert(TestCounterclockwise(), "counterclockwise decreases frequency");
static_assert(TestWrap(true) && TestWrap(false), "crossing the angular seam must not jump");
static_assert(TestJitterAndFineMovement(), "sub-degree movements accumulate without drift");
static_assert(TestLimitsAndReverse(), "clamping does not trap the knob at an endpoint");
static_assert(TestRecontact(), "re-entering from the centre rebases without tuning");
static_assert(TestJump(), "a discontinuous touch sample must be ignored");
static_assert(TestOffGrid(), "off-grid server frequencies enter the FM channel grid in the selected direction");
static_assert(FmDxDial::IsRim(180, 10) && FmDxDial::IsRim(12, 180), "the rim works on every side");
static_assert(!FmDxDial::IsRim(180, 180) && !FmDxDial::IsRim(180, 50), "centre swipes stay available");
