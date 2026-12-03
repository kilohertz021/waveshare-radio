#include "OwrxAdpcm.h"
#include "fixture.h"
constexpr bool RecordedStreamMatchesOfficialDecoder(){
    OwrxAdpcm decoder;uint32_t hash=2166136261u;unsigned count=0;
    for(uint8_t byte:fixture){int16_t pcm[2]={};const auto n=decoder.Push(byte,pcm);
        for(unsigned i=0;i<n;++i){hash=(hash^uint8_t(pcm[i]))*16777619u;hash=(hash^uint8_t(pcm[i]>>8))*16777619u;++count;}}
    return hash==expectedHash&&count==expectedSamples;
}
static_assert(RecordedStreamMatchesOfficialDecoder(),"Recorded SDR audio differs from the official browser decoder");
constexpr bool RejectsInvalidSyncIndex(){
    OwrxAdpcm decoder;int16_t pcm[2]={};
    constexpr uint8_t bad[]={'S','Y','N','C',255,127,0,0,0,0};
    for(uint8_t b:bad)if(decoder.Push(b,pcm))return false;
    return true;
}
static_assert(RejectsInvalidSyncIndex(),"Malformed sync index must not access the step table");
