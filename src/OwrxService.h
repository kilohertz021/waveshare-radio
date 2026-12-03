#pragma once
#include <stdint.h>
#include "OwrxServers.h"

struct OwrxProfile { char id[128]={},name[96]={}; };
struct OwrxSnapshot {
    bool enabled=false,connected=false,haveConfig=false;
    uint32_t frequency=27205000,minimum=25157000,maximum=29253000,step=1000;
    float signal=-150;
    uint32_t audioSamples=0;
    uint32_t rxBytes=0,textFrames=0,binaryFrames=0;
    int lastRead=0,lastOpcode=0;
    char lastText[128]={};
    uint16_t profileCount=0,profilesRevision=0;
    uint16_t serverIndex=0;
    char mode[8]="am",profileId[128]={},profileName[96]="Select band",status[80]="Disconnected";
};
void Owrx_GetSnapshot(OwrxSnapshot &out);
void Owrx_Init();
bool Owrx_SelectServer(unsigned index);
void Owrx_SetEnabled(bool enabled);
void Owrx_Tune(uint32_t frequency);
void Owrx_SetMode(const char *mode);
void Owrx_SetStep(uint32_t step);
bool Owrx_GetProfile(unsigned index,OwrxProfile &out);
void Owrx_SelectProfile(unsigned index);
