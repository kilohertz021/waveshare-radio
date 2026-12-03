#pragma once

#include "WeatherData.h"

enum class WeatherStatus : uint8_t {
    WaitingForWiFi, WaitingForTime, Updating, Ready, Retry, Unavailable
};

struct WeatherSnapshot {
    WeatherData data;
    WeatherStatus status = WeatherStatus::WaitingForWiFi;
    bool available = false;
    uint32_t receivedAtMs = 0;
};

// A low-priority network task; never accesses LVGL or the audio player.
void Weather_Init();
void Weather_GetSnapshot(WeatherSnapshot &out);
