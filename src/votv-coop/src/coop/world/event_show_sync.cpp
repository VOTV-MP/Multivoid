// coop/world/event_show_sync.cpp -- see coop/world/event_show_sync.h.
//
// 0.9.0n. event_fossilBoarWar_C's graph: the first delay's resume (entry 69) spawns the hounds and boars, then plays
// PlaySound2D(piramid_step_far-01, volume 10, pitch 0), PlaySound2D(chamberAppear, 1, 0.5) and
// PlayWorldCameraShake(piramidPingShake_C at camera 0, 10000 inner and outer, falloff 1). hillRollerSpawner_C: its box
// runs Spawn, which makes the rolling props (the prop lane carries them), and then its `Audio` component is activated.

#include "coop/world/event_show_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/camera_shake.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <iterator>
#include <string>

namespace coop::event_show_sync {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBoarWar, "event_show_sync", L"event_fossilBoarWar_C", L"ExecuteUbergraph_event_fossilBoarWar", Declared);
UE_FACT_FN(kRowHillRoller, "event_show_sync", L"hillRollerSpawner_C", L"Spawn", Declared);

constexpr int32_t kBoarResume = 69;   // the first Delay's resume in the boar war's graph
constexpr float kBoarShakeRadius = 10000.f;
constexpr int kTagBase = 0x45530000;  // 'ES', then the row

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
sg::EntryReader g_entry;   // of the one graph a row names an entry of
Counts g_counts;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

bool InMap(const N::EventCuePayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::fabs(p.x) <= N::kMaxCoord &&
           std::fabs(p.y) <= N::kMaxCoord && std::fabs(p.z) <= N::kMaxCoord;
}

// A sound by its object path, loaded when this world has not asked for it yet.
void* Sound(const wchar_t* path) {
    void* const s = E::FindSound(std::wstring(L"SoundWave ") + path);
    return s ? s : ue_wrap::asset_load::LoadObjectByPath(path);
}

// ---- The host's payloads

bool FillNothing(const sg::Call&, N::EventCuePayload&) { return true; }

bool FillPlace(const sg::Call& c, N::EventCuePayload& p) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return false;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    return true;
}

// ---- What the guest plays

// The game shakes at its own camera 0 wherever that player stands, so the guest shakes at its own.
bool PlayBoarWar(const N::EventCuePayload&) {
    void* const local = coop::players::Registry::Get().Local();
    if (!local) return false;
    void* const step = Sound(L"/Game/audio/effects/piramid_step_far-01.piramid_step_far-01");
    void* const appear = Sound(L"/Game/audio/effects/chamberAppear.chamberAppear");
    void* shake = ue_wrap::object_index::ClassByName(L"piramidPingShake_C");
    if (!shake) shake = ue_wrap::asset_load::LoadObjectByPath(L"/Game/meshes/piramid/piramidPingShake.piramidPingShake_C");
    if (step) { E::PlaySound2D(local, step, 10.f, 0.f, 0.f, true); ++g_counts.boarSounds; }
    if (appear) { E::PlaySound2D(local, appear, 1.f, 0.5f, 0.f, true); ++g_counts.boarSounds; }
    const bool shook = shake && E::PlayWorldCameraShake(local, shake, E::GetCameraLocation(), kBoarShakeRadius,
                                                        kBoarShakeRadius, 1.f);
    if (shook) ++g_counts.boarShakes;
    UE_LOGI("event_show: CLIENT the boar war's rumble (sounds %d %d, shake %d)", step ? 1 : 0, appear ? 1 : 0,
            shook ? 1 : 0);
    return step && appear && shook;
}

bool PlayHillRoller(const N::EventCuePayload& p) {
    void* const local = coop::players::Registry::Get().Local();
    E::ClassAudio audio;
    if (!InMap(p) || !local || !E::ReadClassAudio(L"hillRollerSpawner_C", L"Audio_GEN_VARIABLE", audio)) return false;
    E::PlaySoundAtLocation(local, audio.sound, {p.x, p.y, p.z}, audio.falloff, audio.volume, audio.pitch);
    ++g_counts.rollers;
    UE_LOGI("event_show: CLIENT the hill roller's rumble at (%.0f, %.0f, %.0f), vol %.2f pitch %.2f", p.x, p.y, p.z,
            audio.volume, audio.pitch);
    return true;
}

// ---- The table

struct Row {
    uint32_t cue;
    const ue_wrap::facts::Function* fn;
    int32_t entry;  // a graph's EntryPoint, or -1 for any call
    bool after;     // watched after the body, else before it
    bool (*fill)(const sg::Call&, N::EventCuePayload&);  // HOST: the payload; false sends nothing
    bool (*play)(const N::EventCuePayload&);             // CLIENT: false when it was not played whole
};
constexpr Row kRows[] = {
    {kCueBoarWar, &kRowBoarWar, kBoarResume, false, &FillNothing, &PlayBoarWar},
    {kCueHillRoller, &kRowHillRoller, -1, true, &FillPlace, &PlayHillRoller},
};
constexpr int kRowCount = static_cast<int>(std::size(kRows));
bool g_held[kRowCount] = {};   // [dev] a drill's hold on a row's send

void HostFire(const sg::Call& c) {
    const int i = c.tag - kTagBase;
    N::Session* const s = Running(N::Role::Host);
    if (i < 0 || i >= kRowCount || !s || !s->connected() || !c.object) return;
    const Row& r = kRows[i];
    if (r.entry >= 0 && g_entry.Of(c) != r.entry) return;
    N::EventCuePayload p{};
    p.cueId = r.cue;
    if (g_held[i] || !r.fill(c, p)) return;
    const bool ok = s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("event_show: HOST cue %u (%.0f, %.0f, %.0f) sent=%d", r.cue, p.x, p.y, p.z, ok ? 1 : 0);
}

sg::Verdict OnRowPre(const sg::Call& c) {
    HostFire(c);
    return sg::Verdict::Run;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once for each row.
    for (int i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        const bool ok = sg::WatchName(*r.fn, kTagBase + i, r.after ? nullptr : &OnRowPre, r.after ? &HostFire : nullptr);
        if (!ok) UE_LOGE("event_show: the watch on %ls::%ls was refused", r.fn->Class(), r.fn->Name());
    }
}

bool OnCue(const N::EventCuePayload& p) {
    for (const Row& r : kRows) {
        if (r.cue != p.cueId) continue;
        if (Running(N::Role::Client) && !r.play(p)) UE_LOGW("event_show: CLIENT cue %u was not played", p.cueId);
        return true;
    }
    return false;
}

void OnDisconnect() {
    g_counts = {};
    for (bool& held : g_held) held = false;
}

void DevHold(uint32_t cue, bool held) {
    for (int i = 0; i < kRowCount; ++i)
        if (kRows[i].cue == cue) g_held[i] = held;
}

Counts GetCounts() { return g_counts; }

}  // namespace coop::event_show_sync
