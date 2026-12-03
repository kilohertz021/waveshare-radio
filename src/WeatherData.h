#pragma once

#include <stddef.h>
#include <stdint.h>

struct WeatherData {
    float temperatureC = 0;
    float windSpeedMs = 0;
    uint16_t windDirectionDegrees = 0;
    uint8_t humidityPercent = 0;
    uint8_t code = 0;
    bool isDay = true;
    int64_t observedAtUnix = 0;
};

enum class WeatherIcon : uint8_t { Unknown, Clear, PartlyCloudy, Cloudy, Fog, Rain, Snow, Thunder };

constexpr WeatherIcon Weather_IconForCode(int code) {
    switch (code) {
        case 0: case 1: return WeatherIcon::Clear;
        case 2: return WeatherIcon::PartlyCloudy;
        case 3: return WeatherIcon::Cloudy;
        case 45: case 48: return WeatherIcon::Fog;
        case 51: case 53: case 55: case 56: case 57:
        case 61: case 63: case 65: case 66: case 67:
        case 80: case 81: case 82: return WeatherIcon::Rain;
        case 71: case 73: case 75: case 77: case 85: case 86: return WeatherIcon::Snow;
        case 95: case 96: case 97: case 99: return WeatherIcon::Thunder;
        default: return WeatherIcon::Unknown;
    }
}

// Meteorological direction: where the wind comes FROM, clockwise from north.
constexpr uint8_t Weather_WindSector(uint16_t degrees) {
    return (((degrees % 360) * 2 + 22) / 45) % 16;
}

const char *Weather_WindDirection(uint16_t degrees);

// Requires a NUL-terminated response of length bytes; out stays intact on error.
bool Weather_Parse(const char *json, size_t length, WeatherData &out);
