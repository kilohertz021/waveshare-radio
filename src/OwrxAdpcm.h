// SPDX-License-Identifier: AGPL-3.0-only
// C++ adaptation of ImaAdpcmCodec from OpenWebRX/OpenWebRX+ AudioEngine.js:
// https://github.com/luarvique/openwebrx/blob/master/htdocs/lib/AudioEngine.js
// Upstream authors retain their copyright; see that file's Git history.
// C++ adaptation copyright (c) 2026 kilohertz021.
// Licence text: LICENSES/AGPL-3.0-only.txt
#pragma once
#include <stdint.h>

// OpenWebRX IMA ADPCM wire format: SYNC + LE int16 index/predictor,
// then 1001 compressed bytes (low nibble first). State spans WS messages.
struct OwrxAdpcm {
    int index=0, predictor=0, step=0;
    unsigned phase=0, matched=0, headerUsed=0, remaining=0;
    uint8_t header[4]={};
    static constexpr int indices[16]={-1,-1,-1,-1,2,4,6,8,-1,-1,-1,-1,2,4,6,8};
    static constexpr int steps[89]={7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,27086,29794,32767};
    constexpr int16_t Nibble(unsigned n) {
        index+=indices[n]; if(index<0)index=0; if(index>88)index=88;
        int diff=step>>3;
        if(n&1)diff+=step>>2; if(n&2)diff+=step>>1; if(n&4)diff+=step;
        predictor+=(n&8)?-diff:diff;
        if(predictor<-32768)predictor=-32768; if(predictor>32767)predictor=32767;
        step=steps[index]; return int16_t(predictor);
    }
    constexpr unsigned Push(uint8_t b,int16_t (&out)[2]) {
        if(phase==0) {
            constexpr char sync[]="SYNC";
            if(b==uint8_t(sync[matched]))++matched; else matched=b=='S'?1:0;
            if(matched==4){phase=1;headerUsed=0;matched=0;}
        } else if(phase==1) {
            header[headerUsed++]=b;
            if(headerUsed==4) {
                index=int16_t(uint16_t(header[0])|uint16_t(header[1])<<8);
                predictor=int16_t(uint16_t(header[2])|uint16_t(header[3])<<8);
                if(index<0||index>88){phase=0;matched=0;return 0;}
                remaining=1001;phase=2;
            }
        } else {
            out[0]=Nibble(b&15);out[1]=Nibble(b>>4);
            if(--remaining==0){phase=0;matched=0;}
            return 2;
        }
        return 0;
    }
};
