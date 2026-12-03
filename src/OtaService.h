#pragma once
#include <stdint.h>

struct OtaStatus {
    bool open = false, updating = false;
    uint8_t progress = 0;
    uint16_t remainingSeconds = 0;
    char ip[16] = "";
    char code[9] = "";
    char message[80] = "Open UPDATE to enable Wi-Fi upload";
};
void OtaService_Init();
void OtaService_Loop();
void OtaService_Open();
void OtaService_Close();
void OtaService_GetStatus(OtaStatus &out);
void OtaService_ProcessConsole(); // USB maintenance commands; no network shell.
