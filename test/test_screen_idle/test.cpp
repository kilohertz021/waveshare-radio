#include "ScreenIdleState.h"
constexpr bool TestFade() {
    ScreenIdleState s; s.Wake(100);
    return s.Level(45099)==40 && s.Level(46100)==20 && s.Level(47100)==0;
}
constexpr bool TestWakeContact() {
    ScreenIdleState s;
    if (s.Touch(true,48000)) return false;
    if (s.Level(48000)!=40 || s.Touch(true,48100)) return false;
    if (s.Touch(false,48200)) return false;
    return s.Touch(true,48300);
}
constexpr bool TestDuringFade() {
    ScreenIdleState s;
    return !s.Touch(true,46000) && s.Level(46000)==40 && s.consumeTouch;
}
constexpr bool TestLongPressKeepsAwake() {
    ScreenIdleState s;
    for (unsigned i=0;i<120000;i+=1000) if (!s.Touch(true,i)) return false;
    return s.Level(120000)==40;
}
constexpr bool TestWrap() {
    ScreenIdleState s; s.Wake(UINT32_MAX-10000);
    return s.Level(1000)==40 && s.Level(37000)==0;
}
constexpr bool TestMaintenance() {
    ScreenIdleState s; s.heldAwake=true;
    return s.Level(120000)==40 && s.Touch(true,120000);
}
static_assert(TestFade(),"fade starts at 45s and reaches zero in 2s");
static_assert(TestWakeContact(),"the entire waking contact is consumed, next contact works");
static_assert(TestDuringFade(),"touch during fade also wakes without activating controls");
static_assert(TestLongPressKeepsAwake(),"holding the FM dial cannot let the display sleep");
static_assert(TestWrap(),"idle timing survives millis wraparound");
static_assert(TestMaintenance(),"the update window remains awake and interactive");
