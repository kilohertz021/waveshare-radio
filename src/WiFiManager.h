#pragma once
#include "Arduino.h"
#include <WiFi.h>
#include "config.h"

// Function declarations
bool WiFi_Init();
bool WiFi_IsConnected();
void WiFi_Update();      // Non-blocking status update
void WiFi_Reconnect();
void WiFi_PrintStatus();
int WiFi_GetRSSI();

struct WiFiSystemStatus {
    bool connected = false;
    bool homeConfigured = false;
    bool phoneConfigured = false;
    uint8_t selectedProfile = 0;
    char ssid[33] = {};
    char ip[16] = {};
    char message[64] = {};
};
void WiFi_GetSystemStatus(WiFiSystemStatus &out);
bool WiFi_SelectProfile(uint8_t profile);
