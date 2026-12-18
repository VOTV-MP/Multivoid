// ue_wrap/desk/desk_audio.cpp -- see ue_wrap/desk/desk_audio.h.

#include "ue_wrap/desk/desk_audio.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <array>
#include <chrono>
#include <cstring>
#include <string>
#include <unordered_map>

namespace ue_wrap::desk_audio {
namespace {

namespace R = ue_wrap::reflection;

using Clock = std::chrono::steady_clock;

// The frozen wire-order component name table (protocol.h DeskSndComp).
constexpr const wchar_t* kCompNames[] = {
    L"audio_coordKeyPress",     // 0
    L"audio_coordFail",         // 1
    L"audio_coordButtonSound",  // 2
    L"audio_coord_pingSound",   // 3
    L"corrds_loop",             // 4 (loop)
    L"audio_coord_pingLoop",    // 5 (loop)
    L"deny",                    // 6 (the refiner's refusal, fired by Activate)
};
// A name short of kCompCount would leave a component resolved at offset 0, the desk's vtable pointer: the count is held.
static_assert(sizeof(kCompNames) / sizeof(kCompNames[0]) == kCompCount, "one name per desk sound component");

// ---- class-level resolves (persist across level reloads) ----
// One per component, each -1 until resolved (a zero would read as the desk's first word): sized from kCompCount, filled
// at construction, so a count that moves cannot leave an entry at zero.
std::array<int32_t, kCompCount> g_compOff = [] {
    std::array<int32_t, kCompCount> a{};
    a.fill(-1);
    return a;
}();

void*   g_playFn = nullptr;       // AudioComponent:Play(StartTime)
void*   g_setSoundFn = nullptr;   // AudioComponent:SetSound(NewSound)
int32_t g_sigOff = -1;            // signalSound ObjectProperty -- NOT in the wire table
int32_t g_soundOff = -1;          // AudioComponent::Sound (USoundBase*)

class_ready::Group* g_group = nullptr;

// The desk instance's pace: its components are read at most once a second until they are built -- EnsureResolved is
// called from ticks.
Clock::time_point g_nextResolveTry{};

// ---- instance-level cache (refreshed ONLY here / on EnsureResolved -- the
// Func-patch hot path never triggers a walk; see IndexOfComp) ----
void*   g_desk = nullptr;
int32_t g_deskIdx = -1;
void*   g_comps[kCompCount] = {};
void*   g_sigComp = nullptr;      // the desk signalSound (same lifecycle as g_comps)
bool    g_compsValid = false;

// Mirror-side cue cache: short name -> USoundBase* (validated live on use).
// A null entry = NEGATIVE cache (the name failed to resolve once; never
// re-walk per packet -- the install-loop-bomb class).
struct CueEntry { void* obj; int32_t idx; };
std::unordered_map<std::string, CueEntry> g_cueCache;

void RefreshInstanceCache() {
    g_compsValid = false;
    g_desk = nullptr;
    g_sigComp = nullptr;
    if (!class_ready::IsReady(g_group)) return;
    void* d = ue_wrap::console_desk::Instance();
    if (!d) return;
    for (int i = 0; i < kCompCount; ++i) {
        void* comp = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + g_compOff[i]);
        if (!comp) return;  // desk not fully constructed yet; retry next EnsureResolved
        g_comps[i] = comp;
    }
    void* sig = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(d) + g_sigOff);
    if (!sig) return;  // same not-fully-constructed retry as the whitelist comps
    for (int i = 0; i < kCompCount; ++i) {
        if (g_comps[i] == sig) {
            // 7 distinct ObjectProperties can never alias -- if they do, the
            // routing invariant (deck vs DeskSndFx) is broken: refuse the cache.
            UE_LOGW("desk_audio: signalSound aliases whitelist comp %d -- deck routing disabled", i);
            return;
        }
    }
    g_sigComp = sig;
    g_desk = d;
    g_deskIdx = R::InternalIndexOf(d);
    g_compsValid = true;
}


// The desk class and the engine's AudioComponent are loaded, and again each time either is listed anew (class_ready).
// Refused without a component offset, the signalSound field or the two audio verbs: the desk sound lane stays off.
bool OnReady(void*, void* const* classes) {
    void* const deskCls = classes[0];
    void* const audioCls = classes[1];
    bool all = true;
    for (int i = 0; i < kCompCount; ++i) {
        g_compOff[i] = R::FindPropertyOffset(deskCls, kCompNames[i]);
        all = all && g_compOff[i] >= 0;
    }
    g_playFn = R::FindFunction(audioCls, L"Play");
    g_setSoundFn = R::FindFunction(audioCls, L"SetSound");
    g_soundOff = R::FindPropertyOffset(audioCls, L"Sound");
    g_sigOff = R::FindPropertyOffset(deskCls, L"signalSound");
    if (!all || !g_playFn || !g_setSoundFn || g_soundOff < 0 || g_sigOff < 0) {
        UE_LOGW("desk_audio: resolve incomplete (offs=%d play=%d setSound=%d sound=%d sig=%d) -- the desk "
                "sound lane stays off for this listing",
                all ? 1 : 0, g_playFn ? 1 : 0, g_setSoundFn ? 1 : 0, g_soundOff >= 0 ? 1 : 0,
                g_sigOff >= 0 ? 1 : 0);
        return false;
    }
    UE_LOGI("desk_audio: class-level resolve complete (%d comp offsets + signalSound@0x%X + "
            "Sound@0x%X + 2 UFunctions)",
            kCompCount, g_sigOff, g_soundOff);
    return true;
}

// The class-level resolves and the instance cache built from them: the desk the cache names is of the class that went.
void OnGone(void*) {
    g_compOff.fill(-1);
    g_playFn = g_setSoundFn = nullptr;
    g_soundOff = g_sigOff = -1;
    g_compsValid = false;
    g_desk = nullptr;
    g_sigComp = nullptr;
    g_deskIdx = -1;
    for (void*& c : g_comps) c = nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (!g_group) {
        static const wchar_t* const kNames[] = {L"analogDScreenTest_C", L"AudioComponent"};
        g_group = class_ready::Watch(kNames, 2, &OnReady, &OnGone, nullptr);
    }
    if (!class_ready::IsReady(g_group)) return false;
    if (g_compsValid && g_desk && R::IsLiveByIndex(g_desk, g_deskIdx)) return true;

    // The desk's components are an instance, which keeps its own pace: one read a second until they are built.
    const auto now = Clock::now();
    if (now < g_nextResolveTry) return false;
    g_nextResolveTry = now + std::chrono::seconds(1);

    if (!ue_wrap::console_desk::EnsureResolved()) return false;
    RefreshInstanceCache();
    return g_compsValid;
}


bool IsSignalSound(void* comp) {
    // HOT PATH (inside the Deactivate/Activate Func-patch, game-wide): one
    // pointer compare on the miss path; liveness only on a match (the
    // IndexOfComp discipline -- a recycled address must never spoof-route).
    if (!g_compsValid || !comp || comp != g_sigComp) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    return true;
}

bool SelfTestSignalSound(bool on) {
    if (!g_compsValid || !g_sigComp) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    if (on) return component_calls::Activate(g_sigComp, true);   // bReset=true: the measured playSignal operand shape
    return component_calls::CallParamlessNamed(g_sigComp, L"Deactivate");
}

int IndexOfComp(void* comp) {
    // HOT PATH (inside the Func-patch, fires for every BP Play/SetActive
    // game-wide): pure compares against the cached pointers; NEVER walks or
    // resolves. The cache refreshes only via EnsureResolved (tick-driven,
    // backoff-throttled).
    if (!g_compsValid || !comp) return -1;
    for (int i = 0; i < kCompCount; ++i) {
        if (g_comps[i] == comp) {
            // Match (rare: a desk sound) -- validate the desk is still the
            // live instance so a recycled address can never spoof-forward.
            if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return -1; }
            return i;
        }
    }
    return -1;
}

bool ReadCueName(void* comp, char* out, int cap) {
    if (!comp || g_soundOff < 0 || !out || cap <= 1) return false;
    void* snd = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(comp) + g_soundOff);
    if (!snd) return false;
    const std::wstring w = R::ToString(R::NameOf(snd));
    if (w.empty() || static_cast<int>(w.size()) > cap - 1) return false;
    for (size_t i = 0; i < w.size(); ++i) {
        const wchar_t c = w[i];
        if (c < 0x20 || c > 0x7E) return false;  // wire carries ASCII short names only
        out[i] = static_cast<char>(c);
    }
    out[w.size()] = '\0';
    return true;
}

bool ReadLoopActive(int compIdx, bool& outActive) {
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    return component_calls::IsActive(g_comps[compIdx], outActive);
}

bool ReplayPlay(int compIdx, const char* cueName) {
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid || !cueName || !cueName[0])
        return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    void* comp = g_comps[compIdx];

    // Resolve the cue (cached; a FindObject walk only on first sight of a name).
    void* cue = nullptr;
    auto it = g_cueCache.find(cueName);
    if (it != g_cueCache.end()) {
        if (!it->second.obj) return false;  // negative-cached: known-unresolvable name
        if (R::IsLiveByIndex(it->second.obj, it->second.idx)) cue = it->second.obj;
    }
    if (!cue) {
        std::wstring w(cueName, cueName + std::strlen(cueName));
        cue = R::FindObject(w.c_str(), L"SoundCue");
        if (!cue) cue = R::FindObject(w.c_str(), L"SoundWave");
        g_cueCache[cueName] = {cue, cue ? R::InternalIndexOf(cue) : -1};
        if (!cue) return false;  // caller WARNs once; negative-cached above
    }

    // The exact native helper shape: SetSound(NewSound) + Play(0).
    if (g_setSoundFn) {
        ue_wrap::ParamFrame f(g_setSoundFn);
        if (f.valid()) {
            f.Set<void*>(L"NewSound", cue);
            ue_wrap::Call(comp, f);
        }
    }
    ue_wrap::ParamFrame p(g_playFn);
    if (!p.valid()) return false;
    p.Set<float>(L"StartTime", 0.0f);
    return ue_wrap::Call(comp, p);
}

bool ReplaySetActive(int compIdx, bool on) {
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    // ALL measured native ON sites use reset semantics (corrds_loop SetActive(x, true);
    // pingLoop Activate(true)), and the engine ignores bReset on a deactivate, so the mapping is
    // static and costs no wire bit.
    return component_calls::SetActive(g_comps[compIdx], on, on);
}

bool SwapAttenuation(int compIdx, void* att, void*& prev) {
    prev = nullptr;
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    static int32_t s_attOff = -2;
    if (s_attOff == -2) {
        void* const audioCls = R::FindClass(L"AudioComponent");
        s_attOff = audioCls ? R::FindPropertyOffset(audioCls, L"AttenuationSettings") : -1;
    }
    if (s_attOff < 0) return false;
    void** const slot = reinterpret_cast<void**>(static_cast<uint8_t*>(g_comps[compIdx]) + s_attOff);
    prev = *slot;
    *slot = att;
    return true;
}

void* Component(int compIdx) {
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid) return nullptr;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return nullptr; }
    return g_comps[compIdx];
}

bool ReplayActivate(int compIdx) {
    if (compIdx < 0 || compIdx >= kCompCount || !g_compsValid) return false;
    if (!R::IsLiveByIndex(g_desk, g_deskIdx)) { g_compsValid = false; return false; }
    return component_calls::Activate(g_comps[compIdx], true);
}

void ResetCache() {
    g_compsValid = false;
    g_desk = nullptr;
    g_deskIdx = -1;
    for (auto& c : g_comps) c = nullptr;
    g_sigComp = nullptr;
    g_cueCache.clear();
    g_nextResolveTry = {};
}

}  // namespace ue_wrap::desk_audio
