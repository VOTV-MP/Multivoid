// coop/world/boar_war_sync.cpp -- see coop/world/boar_war_sync.h.
//
// 0.9.0n. event_fossilBoarWar_C's event graph: ReceiveBeginPlay's entry runs Delay(1) and returns; the delay's resume
// spawns the hounds and boars (32 rounds of spawnLoc), then PlaySound2D(piramid_step_far-01, volume 10, pitch 0, UI),
// PlaySound2D(chamberAppear, volume 1, pitch 0.5, UI) and PlayWorldCameraShake(piramidPingShake_C, at the event, 10000
// inner and outer, falloff 1), then Delay(120), whose resume destroys it. The graph is entered three times per event, and
// the host's PRE of each event's second entry (the first delay's resume) sends the cue.

#include "coop/world/boar_war_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <unordered_map>

namespace coop::boar_war_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowGraph, "boar_war_sync", L"event_fossilBoarWar_C", L"ExecuteUbergraph_event_fossilBoarWar", Declared);
constexpr int kTagGraph = 0x42575231;   // "BWR1"
constexpr float kShakeRadius = 10000.f;
constexpr float kWorldBound = 2.0e6f;   // a place past this is no place in the map

std::atomic<N::Session*> g_session{nullptr};
bool g_watched = false;
std::unordered_map<void*, int> g_entries;   // HOST: each live event's graph entries so far
uint32_t g_rumbles = 0;

// [dev] boar_war_rumble_off, the boar war drill's red: the rumble stays the host's, as before.
bool Off() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::boar_war_rumble_off);
    return s;
}

// HOST: the graph's resumed entry is the spawn and the rumble after it; its place goes to every client.
sg::Verdict OnGraphPre(const sg::Call& c) {
    const int n = ++g_entries[c.object];
    if (n >= 3) g_entries.erase(c.object);   // the second delay's resume: the event's end
    if (n != 2) return sg::Verdict::Run;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != N::Role::Host) return sg::Verdict::Run;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    N::EventCuePayload p{};
    p.cueId = kCueBoarWar;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    if (!s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))) {
        UE_LOGW("boar_war: the rumble at (%.0f, %.0f, %.0f) was not sent (channel busy)", at.X, at.Y, at.Z);
        return sg::Verdict::Run;
    }
    UE_LOGI("boar_war: the host's boar war rumble at (%.0f, %.0f, %.0f) sent (%u)", at.X, at.Y, at.Z, ++g_rumbles);
    return sg::Verdict::Run;
}

void* Sound(const wchar_t* name) {
    void* s = R::FindObject(name, L"SoundWave");
    return s ? s : R::FindObject(name, L"SoundCue");
}

bool Shake(void* ctx, void* shakeClass, const ue_wrap::FVector& at) {
    static void* sCdo = nullptr;
    static void* sFn = nullptr;
    if (!sCdo) sCdo = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    if (!sFn && sCdo) sFn = R::FindFunction(R::ClassOf(sCdo), L"PlayWorldCameraShake");
    ue_wrap::ParamFrame f(sCdo ? sFn : nullptr);
    return f.valid() && f.Set<void*>(L"WorldContextObject", ctx) && f.Set<void*>(L"Shake", shakeClass) &&
           f.SetRaw(L"Epicenter", &at, sizeof(at)) && f.Set<float>(L"InnerRadius", kShakeRadius) &&
           f.Set<float>(L"OuterRadius", kShakeRadius) && f.Set<float>(L"Falloff", 1.f) &&
           f.Set<bool>(L"bOrientShakeTowardsEpicenter", false) && ue_wrap::Call(sCdo, f);
}

bool InWorld(float v) { return std::isfinite(v) && std::fabs(v) < kWorldBound; }

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    Tick();
}

// The watch is keyed on names, settled when WatchName returns; a gate not up yet refuses, and is asked again.
void Tick() {
    if (g_watched || Off()) return;
    g_watched = sg::WatchName(kRowGraph, kTagGraph, &OnGraphPre, nullptr);
    if (g_watched) UE_LOGI("boar_war: the boar war's graph is watched (its rumble crosses)");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueBoarWar) return false;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (Off() || !s || s->role() != N::Role::Client) return true;
    if (!InWorld(p.x) || !InWorld(p.y) || !InWorld(p.z)) {
        UE_LOGW("boar_war: a rumble cue with no place in the map refused");
        return true;
    }
    void* const ctx = coop::players::Registry::Get().Local();
    if (!ctx) return true;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    void* const step = Sound(L"piramid_step_far-01");
    void* const appear = Sound(L"chamberAppear");
    void* const shake = ue_wrap::object_index::ClassByName(L"piramidPingShake_C");
    E::PlaySound2D(ctx, step, 10.f, 0.f, 0.f, true);
    E::PlaySound2D(ctx, appear, 1.f, 0.5f, 0.f, true);
    const bool shook = shake && Shake(ctx, shake, at);
    UE_LOGI("boar_war: the host's boar war rumble played (sounds %d %d, shake %d) (%u)", step ? 1 : 0, appear ? 1 : 0,
            shook ? 1 : 0, ++g_rumbles);
    return true;
}

void OnDisconnect() {
    if (g_rumbles) UE_LOGI("boar_war: session end -- %u rumbles", g_rumbles);
    g_entries.clear();
    g_rumbles = 0;
    g_session.store(nullptr, std::memory_order_release);
}

uint32_t Rumbles() { return g_rumbles; }

}  // namespace coop::boar_war_sync
