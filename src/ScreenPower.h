#pragma once
#include <stdint.h>
struct ScreenPowerStatus {
    bool dimmed = false;
    bool motionAvailable = false;
    bool wakeTouchConsumed = false;
    uint8_t brightness = 40;
    uint32_t touchWakes = 0, motionWakes = 0;
};
void ScreenPower_Init();
void ScreenPower_Loop(); // UI thread only, alongside LVGL / shared I2C.
void ScreenPower_SetBrightness(uint8_t brightness); // UI thread only.
void ScreenPower_KeepAwake(bool held); // Thread-safe maintenance inhibit.
void ScreenPower_RequestWake();
void ScreenPower_RequestSleep();
void ScreenPower_GetStatus(ScreenPowerStatus &out);
