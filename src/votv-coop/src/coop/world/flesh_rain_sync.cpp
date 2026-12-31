// coop/world/flesh_rain_sync.cpp -- see coop/world/flesh_rain_sync.h.

#include "coop/world/flesh_rain_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"
#include "coop/player/puppet_hide.h"
#include "coop/player/remote_player.h"
#include "coop/world/creature_event_relay.h"
#include "coop/world/sound_relay.h"
#include "coop/world/spawn_authority.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/flesh_rain.h"

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::flesh_rain_sync {
namespace {

namespace N  = coop::net;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace FR = ue_wrap::flesh_rain;
using ue_wrap::FVector;

UE_FACT_FN(kRowBeginPlay, "flesh_rain_sync", L"event_fleshRain_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagBeginPlay = 0x464C5348;   // 'FLSH'
constexpr float kReach = 15000.f;           // a rain's clumps fall within 150 m of the camera it reads

std::atomic<N::Session*> g_session{nullptr};
bool g_asked = false;
// The rain this module is beginning, for the length of its Finish: its begin play runs as it is.
void* g_ours = nullptr;
uint32_t g_played = 0;
// HOST: the rains begun for guests, each with its owner. This lane's own record: served_player's goes with the slot.
struct GuestRain {
    ue_wrap::CachedObjRef rain;
    int slot = 0;
};
std::vector<GuestRain> g_guestRains;
// The slots to judge at the next Tick: a puppet placed, a guest back in this world, the others at a leave.
std::bitset<N::kMaxPeers> g_toJudge;

bool Off() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::flesh_rain_off);   // [dev] red
    return s;
}

// [dev] The drill's red arm `flesh_rain_red`: whether `which` is the thing it takes out.
bool Red(const char* which) {
    static const std::string s = coop::config::ResolveEnum(coop::config_registry::rows::flesh_rain_red);
    return s == which;
}

N::Session* HostSession() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Host ? s : nullptr;
}

// Where a player stands on this host: slot 0 its own body, a client its puppet once that took a pose. A player in a
// nightmare or a visited map (a client's copy is hidden then) is no place in this world, whatever its X and Y say.
bool PlaceOf(int slot, FVector& at) {
    auto& reg = coop::players::Registry::Get();
    if (slot == 0)
        return !coop::level_visit::Visiting() && !ue_wrap::sleep::IsDreaming() && reg.Local() &&
               E::TryGetActorLocation(reg.Local(), at);
    if (coop::puppet_hide::Hidden(static_cast<uint8_t>(slot))) return false;
    coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() && rp->HasPose() && E::TryGetActorLocation(rp->GetActor(), at);
}

bool Under(const FVector& at, const std::vector<FVector>& rainedOn) {
    return std::any_of(rainedOn.begin(), rainedOn.end(), [&](const FVector& r) {
        return (at.X - r.X) * (at.X - r.X) + (at.Y - r.Y) * (at.Y - r.Y) < kReach * kReach;
    });
}

// Begins a rain of `clumps` (below 0: the game's own count) past this module's own gate: a guest's, or a client's intro,
// so it is kept out of the save. Null when it did not begin.
void* BeginOurs(int32_t clumps) {
    void* const rain = FR::Begin();
    if (!rain) return nullptr;
    const bool unsaved = Red("save") || FR::WriteSkipSave(rain, true);
    if (!unsaved) UE_LOGE("flesh_rain_sync: a rain's skipSave cannot be written -- not begun, a save would keep it");
    if (!unsaved || (clumps >= 0 && !FR::SetLeft(rain, clumps))) {
        ue_wrap::engine::DestroyActor(rain);   // never begun: a save would keep it, or it would drop the game's own count
        return nullptr;
    }
    g_ours = rain;
    const bool ok = FR::Finish(rain);
    g_ours = nullptr;
    return ok ? rain : nullptr;
}

void SendCue(N::Session& s, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueFleshRain;
    const bool sent = s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("flesh_rain_sync: slot %d told of the rain (ok=%d)", slot, sent ? 1 : 0);
}

// Ends a rain now, as its own script ends one: its event off, the actor gone. A counter at 0 would still play an intro under
// way at the camera it reads, which is the host's when no guest is served. Where the event cannot be taken back, the counter
// is zeroed and its own script ends it. True when the event went off here.
bool EndRain(void* rain) {
    const bool off = coop::creature_event_relay::RetractEntryOf(rain);
    if (off) ue_wrap::engine::DestroyActor(rain);
    else FR::SetLeft(rain, 0);
    return off;
}

// HOST: a rain of `clumps` (below 0: the game's own count) for `slot`, standing at `at`, unless it stands under one of
// `rainedOn`, which then gains its place.
void RainAbout(int slot, const FVector& at, std::vector<FVector>& rainedOn, int32_t clumps) {
    if (Under(at, rainedOn)) {
        UE_LOGI("flesh_rain_sync: slot %d stands under a rain already", slot);
        return;
    }
    void* const rain = SP::SeamsReady(SP::kPlayerCamera) ? BeginOurs(clumps) : nullptr;
    const bool served = rain && SP::Serve(rain, static_cast<uint8_t>(slot), SP::kPlayerCamera);
    if (served) {
        coop::sound_relay::Mute2DFrom(rain);
        rainedOn.push_back(at);
        GuestRain mine;
        mine.rain.Set(rain);
        mine.slot = slot;
        g_guestRains.push_back(mine);
    } else if (rain) {
        EndRain(rain);   // unserved, it would rain about the host a second time
    }
    UE_LOGI("flesh_rain_sync: a rain for slot %d (begun %d)", slot, served ? 1 : 0);
}

// HOST: ends the rains begun for `slot`, or for every guest (slot 0).
void EndGuestRains(int slot) {
    std::erase_if(g_guestRains, [slot](const GuestRain& g) {
        void* const rain = g.rain.Get();
        if (!rain) return true;   // ended by its own script, or its world is gone
        if (slot != 0 && g.slot != slot) return false;
        const bool off = EndRain(rain);
        UE_LOGI("flesh_rain_sync: the rain begun for slot %d ends (event off %d)", g.slot, off ? 1 : 0);
        return true;
    });
}

void MarkToJudge(uint8_t slot) { g_toJudge.set(slot); }

// HOST: a player judged again while a rain of the host's own still has clumps to drop, with none begun for it, gets one with
// that count. The places rained on are those of the host and of every guest a rain was begun for, now.
void RainJoiner(N::Session& s, int slot) {
    if (Red("joiner") || !s.IsSlotWorldReady(slot)) return;
    if (std::any_of(g_guestRains.begin(), g_guestRains.end(),
                    [slot](const GuestRain& g) { return g.slot == slot && g.rain.Get(); })) return;
    int32_t left = 0;
    for (void* r : FR::Live())
        if (std::none_of(g_guestRains.begin(), g_guestRains.end(), [r](const GuestRain& g) { return g.rain.Is(r); }))
            left = std::max(left, FR::Left(r));
    if (left <= 0) return;
    std::vector<FVector> rainedOn;
    if (FVector me{}; PlaceOf(0, me)) rainedOn.push_back(me);
    for (const GuestRain& g : g_guestRains)
        if (FVector at{}; g.rain.Get() && PlaceOf(g.slot, at)) rainedOn.push_back(at);
    if (FVector at{}; PlaceOf(slot, at)) RainAbout(slot, at, rainedOn, left);
}

sg::Verdict OnBeginPlayPre(const sg::Call& c) {
    if (!c.object || c.object == g_ours) return sg::Verdict::Run;
    if (coop::spawn_authority::IsActiveClientSession() && !Red("own")) {
        ue_wrap::engine::DestroyActor(c.object);
        UE_LOGI("flesh_rain_sync: this client's own flesh rain is refused -- the roll is the host's");
        return sg::Verdict::Cancel;
    }
    N::Session* const s = HostSession();
    if (!s) return sg::Verdict::Run;
    std::vector<FVector> rainedOn;
    if (FVector me{}; PlaceOf(0, me)) rainedOn.push_back(me);
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if (s->IsSlotWorldReady(slot)) {
            SendCue(*s, slot);
            if (FVector at{}; PlaceOf(slot, at)) RainAbout(slot, at, rainedOn, /*clumps=*/-1);
        }
    return sg::Verdict::Run;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_asked || Off()) return;
    g_asked = true;
    coop::puppet_events::AddPlacedListener(&MarkToJudge);
    coop::puppet_hide::AddBackListener(&MarkToJudge);
    if (!sg::WatchName(kRowBeginPlay, kTagBeginPlay, &OnBeginPlayPre, nullptr))
        UE_LOGE("flesh_rain_sync: the script gate took no watch on the rain's begin play -- each machine rolls its own rain");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueFleshRain) return false;
    if (Off() || !coop::spawn_authority::IsActiveClientSession()) return true;   // the host's word alone
    const bool played = BeginOurs(0) != nullptr;
    if (played) ++g_played;
    UE_LOGI("flesh_rain_sync: the host's flesh rain plays its intro here (ok=%d)", played ? 1 : 0);
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = HostSession();
    if (Off() || !s || slot < 1 || slot >= N::kMaxPeers) return;
    const std::vector<void*> rains = FR::Live();
    if (std::none_of(rains.begin(), rains.end(), [](void* r) { return FR::Left(r) > 0; })) return;
    SendCue(*s, slot);
    if (FVector at{}; PlaceOf(slot, at)) g_toJudge.set(slot);   // placed before this edge: RainJoiner refused it then
}

void Tick() {
    if (g_toJudge.none()) return;
    const std::bitset<N::kMaxPeers> marked = g_toJudge;
    g_toJudge.reset();
    N::Session* const s = HostSession();
    if (Off() || !s) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if (marked.test(slot)) RainJoiner(*s, slot);
}

// The end does not ask HostSession: the last guest's departure has set the session to Disconnected before this runs, and only
// a host has a record. With guests left, they are judged again: one who stood under the leaver's rain is under none now.
// The drill's red `lastleave` asks a connected session after all, and the last guest's rain stays.
void OnPeerLeft(int slot) {
    if (slot < 1) return;
    g_toJudge.reset(slot);
    const bool others = HostSession() != nullptr;
    if (!Red("lastleave") || others) EndGuestRains(slot);
    if (!others || Red("share")) return;
    for (int other = 1; other < N::kMaxPeers; ++other)
        if (FVector at{}; other != slot && PlaceOf(other, at)) g_toJudge.set(other);
}

void OnDisconnect() {
    g_toJudge.reset();
    if (!Red("lastleave")) EndGuestRains(0);
    g_session.store(nullptr, std::memory_order_release);
}

uint32_t DevPlayed() { return g_played; }

}  // namespace coop::flesh_rain_sync
