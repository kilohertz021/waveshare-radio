#include "WiFiManager.h"
#include "WiFiProfiles.h"
#include <Preferences.h>
#include <cstring>

bool wifi_available = false;
bool wifi_init_started = false;

namespace {
constexpr uint32_t CONNECT_MS = 12000;
struct Profile { const char *ssid; const char *password; };
const Profile profiles[] = {
    {WIFI_SSID, WIFI_PASSWORD},
    {PHONE_WIFI_SSID, PHONE_WIFI_PASSWORD}
};
Preferences preferences;
bool storageReady = false;
TaskHandle_t networkTask = nullptr;
portMUX_TYPE statusLock = portMUX_INITIALIZER_UNLOCKED;
WiFiSystemStatus systemStatus;
int selectedProfile = 0;
int requestedProfile = -1;
bool reconnectRequested = false;
uint8_t disconnectReason = 0;
bool checkingHotspot = false;

const char *DisconnectText(uint8_t reason) {
    switch (reason) {
        case 201: return "Network not found";
        case 15: case 23: case 202: case 204: return "Authentication failed";
        case 210: case 211: return "Security not compatible";
        case 203: return "Connection refused";
        case 200: return "Signal lost";
        case 212: return "Signal too weak";
        default: return "Connection failed";
    }
}

void OnWiFiEvent(arduino_event_id_t event, arduino_event_info_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        const uint8_t reason = info.wifi_sta_disconnected.reason;
        // Local disconnects during an intentional profile change aren't errors.
        if (reason == 8 || reason == 3) return;
        portENTER_CRITICAL(&statusLock);
        disconnectReason = reason;
        portEXIT_CRITICAL(&statusLock);
        Serial.printf("[WiFi] Disconnected: %u (%s)\n", reason, DisconnectText(reason));
    } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
        portENTER_CRITICAL(&statusLock);
        disconnectReason = 0;
        portEXIT_CRITICAL(&statusLock);
    }
}

bool Configured(int profile) {
    return profile >= 0 && profile < 2 && profiles[profile].ssid[0] != '\0';
}

bool SelectedConnected() {
    return Configured(selectedProfile) && WiFi.status() == WL_CONNECTED &&
           WiFi.SSID() == profiles[selectedProfile].ssid;
}

void PublishStatus() {
    WiFiSystemStatus value;
    value.homeConfigured = Configured(0);
    value.phoneConfigured = Configured(1);
    value.selectedProfile = selectedProfile == 1 ? 1 : 0;
    value.connected = SelectedConnected();
    if (value.connected) {
        strlcpy(value.ssid, WiFi.SSID().c_str(), sizeof(value.ssid));
        strlcpy(value.ip, WiFi.localIP().toString().c_str(), sizeof(value.ip));
    }
    uint8_t reason;
    portENTER_CRITICAL(&statusLock);
    reason = disconnectReason;
    portEXIT_CRITICAL(&statusLock);
    if (checkingHotspot) strlcpy(value.message, "Checking hotspot...", sizeof(value.message));
    else if (!value.connected && reason) {
        snprintf(value.message, sizeof(value.message), "%s (%u)", DisconnectText(reason), reason);
    }
    portENTER_CRITICAL(&statusLock);
    systemStatus = value;
    portEXIT_CRITICAL(&statusLock);
}

void NetworkTask(void *) {
    bool attempting = false;
    bool connectedBefore = false;
    uint32_t lastAttempt = 0;
    bool checkPhone = selectedProfile == 1;
    while (true) {
        int request;
        bool kick;
        portENTER_CRITICAL(&statusLock);
        request = requestedProfile; requestedProfile = -1;
        kick = reconnectRequested; reconnectRequested = false;
        portEXIT_CRITICAL(&statusLock);

        if (Configured(request) && request != selectedProfile) {
            selectedProfile = request;
            if (storageReady) preferences.putUChar("selected", selectedProfile);
            portENTER_CRITICAL(&statusLock);
            disconnectReason = 0;
            portEXIT_CRITICAL(&statusLock);
            attempting = false;
            connectedBefore = false;
            checkPhone = selectedProfile == 1;
        }

        const uint32_t now = millis();
        const bool connected = SelectedConnected();
        if (connected) {
            attempting = false;
            if (!connectedBefore) {
                Serial.printf("[WiFi] %s connected. IP: %s\n",
                    selectedProfile == 0 ? "Home" : "Phone", WiFi.localIP().toString().c_str());
            }
        } else if (Configured(selectedProfile) &&
                   (!attempting || kick || static_cast<uint32_t>(now - lastAttempt) >= CONNECT_MS)) {
            // Retry only the explicitly selected network; never change profiles.
            // Disconnect once and let the SDK finish leaving the old network.
            WiFi.disconnect(false, false, 1000);
            vTaskDelay(pdMS_TO_TICKS(50));
            int32_t channel = 0;
            if (checkPhone) {
                checkingHotspot = true;
                PublishStatus();
                // Directed active scan finds the configured SSID, including a
                // hidden hotspot, without logging other nearby network names.
                const int16_t count = WiFi.scanNetworks(false, true, false, 200, 0,
                                                       profiles[selectedProfile].ssid);
                bool found = false;
                for (int i = 0; i < count; ++i) {
                    if (WiFi.SSID(i) != profiles[selectedProfile].ssid) continue;
                    channel = WiFi.channel(i);
                    found = true;
                    Serial.printf("[WiFi] Phone visible: channel %d, RSSI %d, auth %d\n",
                                  channel, WiFi.RSSI(i), WiFi.encryptionType(i));
                    break;
                }
                if (!found && count >= 0) {
                    portENTER_CRITICAL(&statusLock);
                    disconnectReason = 201;
                    portEXIT_CRITICAL(&statusLock);
                    Serial.println("[WiFi] Phone hotspot not found in directed scan");
                }
                if (count < 0) Serial.printf("[WiFi] Phone scan failed: %d\n", count);
                WiFi.scanDelete();
                checkingHotspot = false;
                checkPhone = false;
            }
            const wl_status_t started = WiFi.begin(profiles[selectedProfile].ssid,
                                                  profiles[selectedProfile].password, channel);
            attempting = true;
            lastAttempt = millis();
            Serial.printf("[WiFi] Connecting to selected %s profile, status %d\n",
                          selectedProfile == 0 ? "Home" : "Phone", started);
        }
        connectedBefore = connected;
        wifi_available = connected;
        PublishStatus();
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}
} // namespace

bool WiFi_Init() {
    if (wifi_init_started) return WiFi_IsConnected();
    storageReady = preferences.begin("kilo-wifi", false);
    const int saved = storageReady ? preferences.getUChar("selected", 0) : 0;
    selectedProfile = InitialWiFiProfile(saved, Configured(0), Configured(1));
    WiFi.persistent(false);
    WiFi.onEvent(OnWiFiEvent);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    PublishStatus();
    wifi_init_started = xTaskCreate(NetworkTask, "WiFiManager", 4096, nullptr, 1, &networkTask) == pdPASS;
    if (!wifi_init_started) Serial.println("[WiFi] Could not start connection manager");
    return WiFi_IsConnected();
}

void WiFi_Update() { /* The background task owns Wi-Fi connection attempts. */ }
bool WiFi_IsConnected() { return WiFi.status() == WL_CONNECTED; }
int WiFi_GetRSSI() { return WiFi_IsConnected() ? WiFi.RSSI() : -100; }
void WiFi_Reconnect() {
    portENTER_CRITICAL(&statusLock);
    reconnectRequested = true;
    portEXIT_CRITICAL(&statusLock);
}
void WiFi_PrintStatus() {
    Serial.printf("WiFi: %s\n", WiFi_IsConnected() ? "Connected" : "Disconnected");
}
void WiFi_GetSystemStatus(WiFiSystemStatus &out) {
    portENTER_CRITICAL(&statusLock);
    out = systemStatus;
    portEXIT_CRITICAL(&statusLock);
}
bool WiFi_SelectProfile(uint8_t profile) {
    if (!Configured(profile)) return false;
    portENTER_CRITICAL(&statusLock);
    requestedProfile = profile;
    portEXIT_CRITICAL(&statusLock);
    return true;
}
