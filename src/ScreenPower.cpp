#include "ScreenPower.h"
#include "ScreenIdleState.h"
#include "MotionGate.h"
#include "Display_ST77916.h"
#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>
#include <atomic>
#include <initializer_list>

namespace {
ScreenIdleState idle;
MotionGate motion;
bool initialized = false;
uint8_t imuAddress = 0, appliedLevel = 255;
uint32_t imuReadyAt = 0, lastSample = 0, lastLog = 0;
bool haveMotionSample = false;
uint32_t touchWakes = 0, motionWakes = 0;
std::atomic<bool> holdAwake{false}, requestWake{false}, requestSleep{false};
portMUX_TYPE statusLock = portMUX_INITIALIZER_UNLOCKED;
ScreenPowerStatus status;
lv_indev_drv_t filteredDriver;
void (*originalRead)(lv_indev_drv_t *, lv_indev_data_t *) = nullptr;

void ApplyLevel() {
    const uint8_t level = idle.Level(millis());
    if (level != appliedLevel) { Set_Backlight(level); appliedLevel = level; }
}
void FilterTouch(lv_indev_drv_t *driver, lv_indev_data_t *data) {
    originalRead(driver, data);
    const bool raw = data->state == LV_INDEV_STATE_PR;
    const uint32_t now = millis();
    const bool waking = raw && idle.Dimming(now) && !idle.consumeTouch;
    const bool allow = idle.Touch(raw, now);
    if (!allow) data->state = LV_INDEV_STATE_REL;
    if (waking) {
        ++touchWakes; ApplyLevel();
        Serial.println("[Screen] Woke by touch; first contact consumed");
    }
}
bool Read(uint8_t address, uint8_t reg, uint8_t *data, size_t length) {
    Wire.beginTransmission(address); Wire.write(reg);
    // The board's Arduino NG I2C HAL requires an initial stopped transaction
    // to register a device handle; use the same stopped register read as its
    // working vendor touch/RTC drivers, including for the first WHO_AM_I read.
    if (Wire.endTransmission(true) != 0) return false;
    if (Wire.requestFrom(address, length) != length) {
        while (Wire.available()) Wire.read();
        return false;
    }
    for (size_t i=0; i<length; ++i) data[i] = Wire.read();
    return true;
}
bool Write(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(imuAddress); Wire.write(reg); Wire.write(value);
    return Wire.endTransmission(true) == 0;
}
void InitMotion() {
    for (const uint8_t address : {uint8_t(0x6B), uint8_t(0x6A)}) {
        Wire.beginTransmission(address);
        const uint8_t probe=Wire.endTransmission(true);
        if (probe) {
            Serial.printf("[Motion] Probe 0x%02X: no ACK (%u)\n",address,probe);
            continue;
        }
        uint8_t id = 0;
        if (Read(address, 0x00, &id, 1) && id == 0x05) { imuAddress = address; break; }
        Serial.printf("[Motion] Probe 0x%02X: unexpected WHO_AM_I 0x%02X\n",address,id);
    }
    if (imuAddress && Write(0x08,0x00) && Write(0x02,0x40) &&
        Write(0x03,0x18) && Write(0x06,0x00) && Write(0x08,0x01)) {
        imuReadyAt = millis() + 200;
        Serial.printf("[Motion] QMI8658 at 0x%02X: accel 31.25 Hz, 4 g\n", imuAddress);
    } else {
        imuAddress = 0;
        Serial.println("[Motion] QMI8658 not detected; touch wake remains available");
    }
}
void PollMotion(uint32_t now) {
    if (!imuAddress || int32_t(now-imuReadyAt) < 0 || uint32_t(now-lastSample) < 50) return;
    lastSample = now;
    uint8_t ready = 0, bytes[6];
    if (!Read(imuAddress,0x2E,&ready,1) || !(ready&1) || !Read(imuAddress,0x35,bytes,6)) return;
    const auto decode = [&](unsigned i) { return int16_t(uint16_t(bytes[i]) | uint16_t(bytes[i+1])<<8) / 8192.0f; };
    if (!haveMotionSample) {
        Serial.printf("[Motion] First accel: %.3f %.3f %.3f g\n",decode(0),decode(2),decode(4));
        haveMotionSample=true;
    }
    const bool pickedUp = motion.Sample(decode(0),decode(2),decode(4),now);
    if (pickedUp && idle.Dimming(now)) {
        idle.Wake(now); idle.consumeTouch=true; ++motionWakes;
        Serial.println("[Screen] Woke by pickup");
    }
}
} // namespace

void ScreenPower_Init() {
    if (initialized) return;
    idle.Wake(millis());
    for (auto input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
        if (lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) continue;
        filteredDriver = *input->driver;
        originalRead = filteredDriver.read_cb;
        filteredDriver.read_cb = FilterTouch;
        lv_indev_drv_update(input,&filteredDriver);
        break;
    }
    InitMotion(); initialized = true;
    Serial.println("[Screen] Idle 45 s, fade 2 s; touch wakes without activating controls");
    ScreenPower_Loop();
}
void ScreenPower_Loop() {
    if (!initialized) return;
    const uint32_t now = millis();
    const bool held = holdAwake.load();
    if (held != idle.heldAwake) {
        const bool wasDimmed=idle.Dimming(now);
        idle.heldAwake=held; idle.Wake(now);
        if (held && wasDimmed) idle.consumeTouch=true;
    }
    if (requestSleep.exchange(false) && !held) idle.activityAt = now-ScreenIdleState::IDLE_MS-ScreenIdleState::FADE_MS;
    if (requestWake.exchange(false)) idle.Wake(now);
    PollMotion(now);
    ApplyLevel();
    const bool dimmed = idle.Dimming(now);
    if (dimmed && appliedLevel == 0 && !lastLog) {
        lastLog = now ? now : 1;
        Serial.println("[Screen] Backlight off; audio keeps running");
    } else if (!dimmed) lastLog = 0;
    portENTER_CRITICAL(&statusLock);
    status.dimmed = dimmed; status.motionAvailable = imuAddress != 0;
    status.brightness = appliedLevel; status.wakeTouchConsumed = idle.consumeTouch;
    status.touchWakes = touchWakes; status.motionWakes = motionWakes;
    portEXIT_CRITICAL(&statusLock);
}
void ScreenPower_SetBrightness(uint8_t brightness) {
    idle.brightness = brightness > 100 ? 100 : brightness;
    idle.Wake(millis()); ApplyLevel();
}
void ScreenPower_KeepAwake(bool held) { holdAwake.store(held); if (held) requestWake.store(true); }
void ScreenPower_RequestWake() { requestWake.store(true); }
void ScreenPower_RequestSleep() { requestSleep.store(true); }
void ScreenPower_GetStatus(ScreenPowerStatus &out) {
    portENTER_CRITICAL(&statusLock); out = status; portEXIT_CRITICAL(&statusLock);
}
