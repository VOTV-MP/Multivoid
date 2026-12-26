// coop/creatures/creature_show_natives.cpp -- see creature_show_natives.h. A show is a native every Blueprint calls, so
// each has a pre hook whose first question is one word: is a shown run open on this thread?

#include "creature_show_natives.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

namespace coop::creature_show_natives {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace H  = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowPlayAt, "creature_show_host", L"GameplayStatics", L"PlaySoundAtLocation", Declared);
UE_FACT_FN(kRowSpawnSoundAt, "creature_show_host", L"GameplayStatics", L"SpawnSoundAtLocation", Declared);
UE_FACT_FN(kRowEmitterAt, "creature_show_host", L"GameplayStatics", L"SpawnEmitterAtLocation", Declared);
UE_FACT_FN(kRowMontage, "creature_show_host", L"PlayMontageCallbackProxy", L"CreateProxyObjectForPlayMontage",
           Declared);
UE_FACT_FN(kRowSoundOn, "creature_show_host", L"GameplayStatics", L"SpawnSoundAttached", Declared);
UE_FACT_FN(kRowEmitterOn, "creature_show_host", L"GameplayStatics", L"SpawnEmitterAttached", Declared);
UE_FACT_FN(kRowPlayFlat, "creature_show_host", L"GameplayStatics", L"PlaySound2D", Declared);
UE_FACT_FN(kRowAudioPlay, "creature_show_host", L"AudioComponent", L"Play", Declared);
UE_FACT_FN(kRowAudioSetSound, "creature_show_host", L"AudioComponent", L"SetSound", Declared);
UE_FACT_FN(kRowAudioStop, "creature_show_host", L"AudioComponent", L"Stop", Declared);
UE_FACT_FN(kRowActivate, "creature_show_host", L"ActorComponent", L"Activate", Declared);
UE_FACT_FN(kRowDeactivate, "creature_show_host", L"ActorComponent", L"Deactivate", Declared);
UE_FACT_FN(kRowSetActive, "creature_show_host", L"ActorComponent", L"SetActive", Declared);

struct Native {
    const ue_wrap::facts::Function* row;
    const wchar_t* param[kParams];
};
const Native kNative[kVerbs] = {
    {&kRowPlayAt, {L"WorldContextObject", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                   L"PitchMultiplier", L"AttenuationSettings"}},
    {&kRowSpawnSoundAt, {L"WorldContextObject", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                         L"PitchMultiplier", L"AttenuationSettings"}},
    {&kRowEmitterAt, {L"WorldContextObject", L"EmitterTemplate", L"Location", L"Rotation", L"Scale"}},
    {&kRowMontage, {L"InSkeletalMeshComponent", L"MontageToPlay", nullptr, nullptr, nullptr, nullptr, L"PlayRate",
                    nullptr, L"StartingPosition", L"StartingSection"}},
    {&kRowSoundOn, {L"AttachToComponent", L"Sound", L"Location", nullptr, nullptr, L"VolumeMultiplier",
                    L"PitchMultiplier", L"AttenuationSettings", nullptr, nullptr, nullptr, L"LocationType"}},
    {&kRowEmitterOn, {L"AttachToComponent", L"EmitterTemplate", L"Location", L"Rotation", L"Scale", nullptr, nullptr,
                      nullptr, nullptr, nullptr, nullptr, L"LocationType", L"AttachPointName"}},
    {&kRowPlayFlat, {L"WorldContextObject", L"Sound", nullptr, nullptr, nullptr, L"VolumeMultiplier",
                     L"PitchMultiplier"}},
    {&kRowAudioPlay, {}},
    {&kRowAudioSetSound, {}},
    {&kRowAudioStop, {}},
    {&kRowActivate, {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                     L"bReset"}},
    {&kRowDeactivate, {}},
    {&kRowSetActive, {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                      L"bReset", nullptr, nullptr, L"bNewActive"}},
};

struct Installed {
    void* fn = nullptr;
    bool refused = false;
    int32_t at[kParams] = {};
};
Installed g_hook[kVerbs];

CallFn g_on = nullptr;
uintptr_t g_shownBit = 0;

template <int V>
sg::Verdict Pre(void* context, void* sourceObject, const uint8_t* parms) {
    if (sg::ChainBits() & g_shownBit) g_on(V, context, sourceObject, parms);
    return sg::Verdict::Run;
}
constexpr H::PreNativeCallback kPre[kVerbs] = {&Pre<0>, &Pre<1>, &Pre<2>, &Pre<3>, &Pre<4>, &Pre<5>,  &Pre<6>,
                                               &Pre<7>, &Pre<8>, &Pre<9>, &Pre<10>, &Pre<11>, &Pre<12>};
static_assert(kVerbs == 13, "kPre holds a callback for every verb");

}  // namespace

int Install(CallFn on, uintptr_t shownBit) {
    g_on = on;
    g_shownBit = shownBit;
    int in = 0;
    for (int v = 0; v < kVerbs; ++v) {
        Installed& hook = g_hook[v];
        if (hook.fn) ++in;
        if (hook.fn || hook.refused) continue;
        const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(*kNative[v].row);
        if (!fn) continue;
        for (int p = 0; p < kParams; ++p) {
            const wchar_t* const name = kNative[v].param[p];
            hook.at[p] = name ? R::FindParamOffset(fn.Fn(), name) : -1;
            if (name && hook.at[p] < 0)
                UE_LOGW("creature_show: HOST %ls has no parameter %ls -- it reads as default", kNative[v].row->Name(),
                        name);
        }
        if (!H::InstallPreHook(fn, kPre[v], /*armed=*/false)) {
            hook.refused = true;
            UE_LOGE("creature_show: HOST the pre hook on %ls was refused -- its shows are not sent",
                    kNative[v].row->Name());
            continue;
        }
        hook.fn = fn.Fn();
        ++in;
    }
    return in;
}

void SetArmed(bool armed) {
    for (int v = 0; v < kVerbs; ++v)
        if (g_hook[v].fn) H::SetArmed(g_hook[v].fn, kPre[v], armed);
}

const int32_t* ParamsOf(int verb) { return g_hook[verb].at; }

}  // namespace coop::creature_show_natives
