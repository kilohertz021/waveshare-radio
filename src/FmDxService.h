#pragma once
#include <Arduino.h>

struct FmDxServer {
    char name[72];
    char url[192];
};

struct FmDxSnapshot {
    bool enabled = false;
    bool connected = false;
    bool catalogLoading = false;
    bool haveFrequency = false;
    bool stereo = false;
    uint16_t serverCount = 1;
    uint16_t catalogRevision = 0;
    uint32_t frequencyKhz = 87700;
    float signalDbf = 0;
    char station[40] = "";
    char status[64] = "Disconnected";
    char catalogStatus[64] = "Public servers from FMDX.org";
    FmDxServer server = {"kilohertz", "https://radio.kilohertz021.org"};
};

void FmDx_Init();
void FmDx_GetSnapshot(FmDxSnapshot &out);
void FmDx_SetEnabled(bool enabled);
void FmDx_Tune(uint32_t frequencyKhz);
void FmDx_LoadServers();
bool FmDx_GetServer(uint16_t index, FmDxServer &out);
void FmDx_SelectServer(uint16_t index);
