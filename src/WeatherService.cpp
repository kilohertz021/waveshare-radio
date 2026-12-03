#include "WeatherService.h"

#include <Arduino.h>
#include <WiFi.h>
#include <cstring>
#include <time.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>

namespace {
constexpr char WEATHER_URL[] =
    "https://api.open-meteo.com/v1/forecast?latitude=45.25167&longitude=19.83694"
    "&current=temperature_2m,relative_humidity_2m,weather_code,is_day,wind_speed_10m,wind_direction_10m"
    "&temperature_unit=celsius&wind_speed_unit=ms&timeformat=unixtime&forecast_days=1";
constexpr uint32_t UPDATE_MS = 15 * 60 * 1000;
constexpr uint32_t RETRY_MS = 60 * 1000;
constexpr size_t RESPONSE_CAPACITY = 2048;

portMUX_TYPE snapshotLock = portMUX_INITIALIZER_UNLOCKED;
WeatherSnapshot snapshot;
TaskHandle_t weatherTask = nullptr;
// Only the weather task uses this bounded buffer; it does not consume UI heap.
char responseBody[RESPONSE_CAPACITY];

struct Response {
    size_t length = 0;
    bool overflow = false;
};

void SetStatus(WeatherStatus status) {
    portENTER_CRITICAL(&snapshotLock);
    snapshot.status = status;
    portEXIT_CRITICAL(&snapshotLock);
}

esp_err_t HttpEvent(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    Response *response = static_cast<Response *>(event->user_data);
    const size_t count = static_cast<size_t>(event->data_len);
    if (response->length + count >= RESPONSE_CAPACITY) {
        response->overflow = true;
        return ESP_FAIL;
    }
    std::memcpy(responseBody + response->length, event->data, count);
    response->length += count;
    responseBody[response->length] = '\0';
    return ESP_OK;
}

bool FetchWeather(WeatherData &out) {
    Response response;
    responseBody[0] = '\0';
    esp_http_client_config_t config = {};
    config.url = WEATHER_URL;
    config.timeout_ms = 8000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = true;
    config.buffer_size = 1024;
    config.event_handler = HttpEvent;
    config.user_data = &response;
    config.user_agent = "KilohertzWeather/1.0";
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;

    const esp_err_t result = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (result != ESP_OK || status != 200 || response.overflow) {
        Serial.printf("[Weather] Request failed: %s, HTTP %d\n", esp_err_to_name(result), status);
        return false;
    }
    if (!Weather_Parse(responseBody, response.length, out)) {
        Serial.println("[Weather] Invalid response, retaining last weather data");
        return false;
    }
    return true;
}

void WeatherTask(void *) {
    bool attempted = false;
    bool wasConnected = false;
    uint32_t lastAttempt = 0;
    uint32_t waitMs = 0;
    WeatherStatus settledStatus = WeatherStatus::Retry;
    while (true) {
        const bool connected = WiFi.status() == WL_CONNECTED;
        const uint32_t now = millis();
        if (!connected) {
            SetStatus(WeatherStatus::WaitingForWiFi);
        } else if (time(nullptr) < 1577836800) {
            // HTTPS certificate validation needs the NTP-synchronized clock.
            SetStatus(WeatherStatus::WaitingForTime);
        } else if (!attempted || static_cast<uint32_t>(now - lastAttempt) >= waitMs ||
                   (!wasConnected && static_cast<uint32_t>(now - lastAttempt) >= RETRY_MS)) {
            attempted = true;
            lastAttempt = now;
            SetStatus(WeatherStatus::Updating);
            WeatherData data;
            if (FetchWeather(data)) {
                const uint32_t receivedAtMs = millis();
                portENTER_CRITICAL(&snapshotLock);
                snapshot.data = data;
                snapshot.available = true;
                snapshot.receivedAtMs = receivedAtMs;
                snapshot.status = WeatherStatus::Ready;
                portEXIT_CRITICAL(&snapshotLock);
                waitMs = UPDATE_MS;
                settledStatus = WeatherStatus::Ready;
                Serial.printf("[Weather] Novi Sad: %.1f C, %u%%, %.1f m/s %s\n",
                    data.temperatureC, data.humidityPercent, data.windSpeedMs,
                    Weather_WindDirection(data.windDirectionDegrees));
            } else {
                SetStatus(WeatherStatus::Retry);
                waitMs = RETRY_MS;
                settledStatus = WeatherStatus::Retry;
            }
        } else {
            SetStatus(settledStatus);
        }
        wasConnected = connected;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
} // namespace

void Weather_Init() {
    if (weatherTask) return;
    if (xTaskCreate(WeatherTask, "Weather", 8192, nullptr, 1, &weatherTask) != pdPASS) {
        SetStatus(WeatherStatus::Unavailable);
        Serial.println("[Weather] Could not start weather task");
    }
}

void Weather_GetSnapshot(WeatherSnapshot &out) {
    portENTER_CRITICAL(&snapshotLock);
    out = snapshot;
    portEXIT_CRITICAL(&snapshotLock);
}
