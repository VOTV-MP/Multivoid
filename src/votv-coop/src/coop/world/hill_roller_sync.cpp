// coop/world/hill_roller_sync.cpp -- see coop/world/hill_roller_sync.h.
//
// 0.9.0n. hillRollerSpawner_C: the box's begin overlap (once), or a debug one's begin play, runs Spawn and then
// Audio.Activate(false); Audio's end clears the event and destroys the actor. trigger_eventer_C, a level actor, names the
// class, so it is loaded in every world.

#include "coop/world/hill_roller_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cwchar>

namespace coop::hill_roller_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

constexpr const wchar_t* kClass = L"hillRollerSpawner_C";
UE_FACT_FN(kRowSpawn, "hill_roller_sync", L"hillRollerSpawner_C", L"Spawn", Declared);
constexpr int kTag = 0x4852524C;   // 'HRRL'

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
uint32_t g_played = 0;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

void OnSpawnPost(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    ue_wrap::FVector at{};
    if (c.tag != kTag || !s || !s->connected() || !c.object || !E::TryGetActorLocation(c.object, at)) return;
    N::EventCuePayload p{};
    p.cueId = kCueHillRumble;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("hill_roller: HOST a hill roller went off at (%.0f,%.0f,%.0f) -- sent=%d", at.X, at.Y, at.Z, ok ? 1 : 0);
}

// The audio component every spawner of the class is made from: it holds the sound, its falloff, volume and pitch.
void* AudioTemplate() {
    void* const cls = ue_wrap::object_index::ClassByName(kClass);
    if (!cls) return nullptr;
    for (const R::ObjectRef& o : R::ChildObjectsOf(cls))
        if (o.className == L"AudioComponent" && ::_wcsicmp(o.name.c_str(), L"Audio_GEN_VARIABLE") == 0) return o.object;
    return nullptr;
}

template <class T>
bool Field(void* obj, const wchar_t* name, T& out) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return false;
    out = *reinterpret_cast<const T*>(static_cast<const uint8_t*>(obj) + off);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowSpawn, kTag, nullptr, &OnSpawnPost)) UE_LOGI("hill_roller: the hill roller's spawn is watched");
    else UE_LOGE("hill_roller: the watch on %ls::%ls was refused", kRowSpawn.Class(), kRowSpawn.Name());
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueHillRumble) return false;
    if (!Running(N::Role::Client) || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    void* const local = coop::players::Registry::Get().Local();
    void* const audio = AudioTemplate();
    void* sound = nullptr;
    void* falloff = nullptr;
    float volume = 1.f, pitch = 1.f;
    if (!local || !audio || !Field(audio, L"Sound", sound) || !sound || !Field(audio, L"AttenuationSettings", falloff) ||
        !Field(audio, L"VolumeMultiplier", volume) || !Field(audio, L"PitchMultiplier", pitch)) {
        UE_LOGW("hill_roller: CLIENT the rumble did not resolve (player=%d component=%d sound=%d) -- not played", local ? 1 : 0,
                audio ? 1 : 0, sound ? 1 : 0);
        return true;
    }
    E::PlaySoundAtLocation(local, sound, {p.x, p.y, p.z}, falloff, volume, pitch);
    ++g_played;
    UE_LOGI("hill_roller: CLIENT the rumble %ls played at (%.0f,%.0f,%.0f), falloff=%d vol=%.2f pitch=%.2f",
            E::SoundName(sound).c_str(), p.x, p.y, p.z, falloff ? 1 : 0, volume, pitch);
    return true;
}

void OnDisconnect() {
    g_played = 0;
    g_session.store(nullptr, std::memory_order_release);
}

uint32_t Played() { return g_played; }

}  // namespace coop::hill_roller_sync
