#include "MotionGate.h"
constexpr bool TestRestAndPickup() {
    MotionGate m;
    for (uint32_t t=0;t<=2200;t+=50) if (m.Sample(0,0,1,t)) return false;
    if (!m.armed || m.Sample(.25f,0,.97f,2250)) return false;
    return m.Sample(.30f,0,.95f,2300) && !m.armed;
}
constexpr bool TestSpike() {
    MotionGate m;
    for (uint32_t t=0;t<=2200;t+=50) m.Sample(0,0,1,t);
    if (m.Sample(.4f,0,1,2250) || m.Sample(0,0,1,2300)) return false;
    return !m.Sample(0,0,1,2350);
}
constexpr bool TestWalkingDoesNotRearm() {
    MotionGate m;
    for (uint32_t t=0;t<=2200;t+=50) m.Sample(0,0,1,t);
    m.Sample(.4f,0,1,2250); m.Sample(.4f,0,1,2300);
    for (uint32_t t=2350;t<10000;t+=50)
        if (m.Sample(t%100 ? .3f:-.3f,0,1,t)) return false;
    return !m.armed;
}
constexpr bool TestInvalid() {
    MotionGate m; m.Sample(0,0,1,0);
    return !m.Sample(0,0,0,3000) && !m.seeded;
}
static_assert(TestRestAndPickup(),"pickup requires stable rest and two confirming samples");
static_assert(TestSpike(),"one vibration spike must not wake the screen");
static_assert(TestWalkingDoesNotRearm(),"continuous motion cannot wake the screen repeatedly");
static_assert(TestInvalid(),"invalid sensor readings must not trigger pickup");
