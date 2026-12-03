#include "OwrxTuningState.h"
// Differential messages recorded from the live server switching 40m -> 80m.
constexpr bool SparseProfileChangesKeepBandwidth(){
    OwrxTuningState s;OwrxConfigPatch initial;
    initial.hasCenter=initial.hasBandwidth=initial.hasFrequency=true;
    initial.center=7135000;initial.bandwidth=4096000;initial.frequency=7135000;s.Apply(initial);
    OwrxConfigPatch profile;profile.hasFrequency=profile.hasOffset=true;
    profile.frequency=3700000;profile.offset=-3435000;s.Apply(profile);
    if(s.frequency!=3700000||s.bandwidth!=4096000||!s.Ready())return false;
    OwrxConfigPatch center;center.hasCenter=center.hasOffset=true;center.center=3500000;center.offset=200000;s.Apply(center);
    return s.frequency==3700000&&s.Minimum()==1452000&&s.Maximum()==5548000;
}
static_assert(SparseProfileChangesKeepBandwidth(),"A sparse center update must not collapse tuning to a single frequency");
constexpr bool NoFrequencyInPatchPreservesDial(){
    OwrxTuningState s;OwrxConfigPatch p;p.hasCenter=p.hasBandwidth=true;p.center=3500000;p.bandwidth=4096000;s.Apply(p);
    s.frequency=3712000;s.Apply(OwrxConfigPatch{});
    return s.frequency==3712000&&s.Ready();
}
static_assert(NoFrequencyInPatchPreservesDial(),"Unrelated config must preserve user tuning");
