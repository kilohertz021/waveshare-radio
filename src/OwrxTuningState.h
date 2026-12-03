#pragma once
#include <stdint.h>

struct OwrxConfigPatch {
    bool hasCenter=false,hasBandwidth=false,hasFrequency=false,hasOffset=false;
    uint32_t center=0,bandwidth=0,frequency=0;
    int32_t offset=0;
};
// OpenWebRX sends differential config messages, including separate profile,
// center-frequency and sample-rate updates. Missing fields must survive.
struct OwrxTuningState {
    uint32_t center=0,bandwidth=0,frequency=0;
    bool haveCenter=false,haveBandwidth=false;
    constexpr void Apply(const OwrxConfigPatch &p) {
        const int64_t previousOffset=haveCenter?int64_t(frequency)-center:0;
        if(p.hasCenter){center=p.center;haveCenter=true;}
        if(p.hasBandwidth&&p.bandwidth){bandwidth=p.bandwidth;haveBandwidth=true;}
        int64_t tuned=frequency;
        if(p.hasFrequency)tuned=p.frequency;
        else if(p.hasOffset&&haveCenter)tuned=int64_t(center)+p.offset;
        else if(p.hasCenter)tuned=int64_t(center)+previousOffset;
        frequency=uint32_t(tuned<0?0:tuned>UINT32_MAX?UINT32_MAX:tuned);
    }
    constexpr uint32_t Minimum() const{return center>bandwidth/2?center-bandwidth/2:0;}
    constexpr uint32_t Maximum() const{return uint64_t(center)+bandwidth/2>UINT32_MAX?UINT32_MAX:center+bandwidth/2;}
    constexpr bool Ready() const{return haveCenter&&haveBandwidth&&bandwidth>0;}
};
