#include "WeatherData.h"

#include <cmath>
#include <cstring>
#include <cJSON.h>

namespace {
bool Number(const cJSON *object, const char *key, double low, double high, double &out) {
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(object, key);
    if (!cJSON_IsNumber(value) || !std::isfinite(value->valuedouble) ||
        value->valuedouble < low || value->valuedouble > high) return false;
    out = value->valuedouble;
    return true;
}

bool Unit(const cJSON *units, const char *key, const char *expected) {
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(units, key);
    return cJSON_IsString(value) && value->valuestring &&
           std::strcmp(value->valuestring, expected) == 0;
}
} // namespace

const char *Weather_WindDirection(uint16_t degrees) {
    static const char *const directions[] = {
        "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
        "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"
    };
    return directions[Weather_WindSector(degrees)];
}

bool Weather_Parse(const char *json, size_t length, WeatherData &out) {
    if (!json || length == 0) return false;
    cJSON *root = cJSON_ParseWithLengthOpts(json, length + 1, nullptr, true);
    if (!root) return false;

    const cJSON *current = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *units = cJSON_GetObjectItemCaseSensitive(root, "current_units");
    double temperature, humidity, wind, direction, code, isDay, timestamp;
    const bool valid = cJSON_IsObject(current) && cJSON_IsObject(units) &&
        Unit(units, "temperature_2m", "\xC2\xB0" "C") &&
        Unit(units, "relative_humidity_2m", "%") &&
        Unit(units, "wind_speed_10m", "m/s") && Unit(units, "time", "unixtime") &&
        Number(current, "temperature_2m", -100, 70, temperature) &&
        Number(current, "relative_humidity_2m", 0, 100, humidity) &&
        Number(current, "wind_speed_10m", 0, 150, wind) &&
        Number(current, "wind_direction_10m", 0, 360, direction) &&
        Number(current, "weather_code", 0, 99, code) &&
        Number(current, "is_day", 0, 1, isDay) &&
        Number(current, "time", 1577836800.0, 4102444800.0, timestamp) &&
        std::floor(code) == code && std::floor(isDay) == isDay;

    if (valid) {
        WeatherData parsed;
        parsed.temperatureC = static_cast<float>(temperature);
        parsed.humidityPercent = static_cast<uint8_t>(std::lround(humidity));
        parsed.windSpeedMs = static_cast<float>(wind);
        parsed.windDirectionDegrees = static_cast<uint16_t>(std::lround(direction));
        parsed.code = static_cast<uint8_t>(code);
        parsed.isDay = isDay == 1;
        parsed.observedAtUnix = static_cast<int64_t>(timestamp);
        out = parsed;
    }
    cJSON_Delete(root);
    return valid;
}

// Boundary checks run at compile time on the actual firmware implementation.
static_assert(Weather_WindSector(0) == 0 && Weather_WindSector(360) == 0, "North wrap");
static_assert(Weather_WindSector(11) == 0 && Weather_WindSector(12) == 1, "N/NNE boundary");
static_assert(Weather_WindSector(90) == 4 && Weather_WindSector(180) == 8 &&
              Weather_WindSector(270) == 12, "Cardinal wind directions");
static_assert(Weather_WindSector(348) == 15 && Weather_WindSector(349) == 0, "NNW/N boundary");
static_assert(Weather_IconForCode(0) == WeatherIcon::Clear &&
              Weather_IconForCode(48) == WeatherIcon::Fog &&
              Weather_IconForCode(67) == WeatherIcon::Rain &&
              Weather_IconForCode(86) == WeatherIcon::Snow &&
              Weather_IconForCode(97) == WeatherIcon::Thunder &&
              Weather_IconForCode(-1) == WeatherIcon::Unknown, "WMO icon categories");
