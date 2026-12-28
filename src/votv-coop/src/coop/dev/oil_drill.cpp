// coop/dev/oil_drill.cpp -- see coop/dev/oil_drill.h.
//
// The spill lane's word for a stain, its element's bind and a marker ride one ordered stream, so a marker sent once the
// lane holds nothing back is behind the stain's own word. A bound only says INVALID.

#include "coop/dev/oil_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/spill_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::oil_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "oil";
constexpr const wchar_t* kStain = L"grime_oil_C";
enum class Arm : uint8_t { Off, Live, Join };

// Host to slot 1: kStainAt (a stain's place), kAllSaid (how many), kEndedAt (the place of the one it ended), kEnded. Slot 1
// answers kHeld (how many places hold exactly one) and kGone (1 when the ended one is gone here).
constexpr uint32_t kEnded = 1, kStainAt = 2, kAllSaid = 3, kEndedAt = 4, kHeld = 5, kGone = 6;
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr uint64_t kBoundMs = 120000;
constexpr uint64_t kLookMs = 5000;  // slot 1 looks this long before it answers short: a word is applied a tick after it came
constexpr size_t kWant = 3, kMost = 64;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false;
int g_step = 0;
uint32_t g_markBase = 0;
uint64_t g_stepAt = 0, g_firedAt = 0;
std::vector<uint32_t> g_before;   // HOST: the places that held a stain before the prank
std::vector<uint32_t> g_places;   // the prank's stains
ue_wrap::CachedObjRef g_first;    // HOST: the stain it ends

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::oil_drill);
        return v == "live" ? Arm::Live : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

void Go(int step) {
    g_step = step;
    g_stepAt = ::GetTickCount64();
}
bool Past(uint64_t ms) { return ::GetTickCount64() - g_stepAt > ms; }

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kOil, token);
    else DM::Send(*g_session, DM::Tag::kOil, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

// The value said last with `word`, or kNone; every value of it into `all`.
uint32_t Heard(uint32_t word, std::vector<uint32_t>* all = nullptr) {
    uint32_t v = kNone;
    const uint32_t n = DM::Count(DM::Tag::kOil) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kOil, g_markBase + k);
        if ((t >> 24) != word) continue;
        v = t & 0xFFFFFFu;
        if (all) all->push_back(v);
    }
    return v;
}

// 24 bits of a decal's place, the same on every peer: a copy lies at the host's own floats.
uint32_t PlaceHash(const ue_wrap::FVector& at) {
    uint32_t bits[3];
    std::memcpy(bits, &at, sizeof(bits));
    uint32_t h = 2166136261u;
    for (const uint32_t b : bits) h = (h ^ b) * 16777619u;
    return (h ^ (h >> 24)) & 0xFFFFFFu;
}

struct Stain {
    void* actor;
    uint32_t place;
};
std::vector<Stain> Stains() {
    std::vector<Stain> out;
    void* found[kMost];
    const int32_t n = ue_wrap::world_instances::Find(kStain, found, static_cast<int32_t>(kMost));
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector at{};
        if (found[i] && R::IsLive(found[i]) && E::TryGetActorLocation(found[i], at)) out.push_back({found[i], PlaceHash(at)});
    }
    return out;
}

size_t CountAt(const std::vector<Stain>& stains, uint32_t place) {
    return static_cast<size_t>(std::count_if(stains.begin(), stains.end(), [place](const Stain& s) { return s.place == place; }));
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// Whether a spawner of the prank still waits to be out of sight.
bool SpawnerWaits() {
    void* one[1] = {};
    return ue_wrap::world_instances::Find(L"oilStainSpawn_C", one, 1) > 0 && one[0] && R::IsLive(one[0]);
}

// The prank, by the game's own special event. A fire in a session's first frames is dropped, so it is asked for again while
// it has left neither a spawner nor a stain.
bool RunPrank() {
    g_firedAt = ::GetTickCount64();
    return coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::SpecialEvent, L"oil", L"None");
}

void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case 0:
        if (!coop::host_world_settle::Settled() || (CurrentArm() == Arm::Live && !GuestIn(s))) return;
        if (CurrentArm() == Arm::Join && s.IsSlotWorldReady(1))
            return End(RV::Outcome::Invalid, "slot 1 was in the world before the prank");
        for (const Stain& st : Stains()) g_before.push_back(st.place);
        if (!RunPrank()) return End(RV::Outcome::Invalid, "the oil prank did not run");
        return Go(1);
    case 1: {  // a spawner leaves its stain once nobody has looked at it for a second
        g_places.clear();
        g_first.Set(nullptr);
        bool waiting = false;
        for (const Stain& st : Stains()) {
            if (std::count(g_before.begin(), g_before.end(), st.place)) continue;
            waiting = waiting || coop::spill_sync::HoldsForBroadcast(st.actor);
            if (g_places.empty()) g_first.Set(st.actor);
            g_places.push_back(st.place);
        }
        if (g_places.empty() && !SpawnerWaits() && ::GetTickCount64() - g_firedAt > kLookMs) RunPrank();
        if (g_places.size() < kWant || waiting) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "the prank left %zu stain(s) here in two minutes", g_places.size());
            return;
        }
        UE_LOGI("[OIL-DRILL] [H] the prank left %zu stain(s); %zu stood before it", g_places.size(), g_before.size());
        return Go(2);
    }
    case 2:
        if (!GuestIn(s)) return;
        for (const uint32_t place : g_places) Say(kStainAt, place);
        Say(kAllSaid, static_cast<uint32_t>(g_places.size()));
        return Go(3);
    case 3: {
        const uint32_t held = Heard(kHeld);
        if (held == kNone) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 did not answer");
            return;
        }
        if (held != g_places.size())
            return End(RV::Outcome::Fail, "slot 1 holds exactly one stain at %u of the host's %zu places", held, g_places.size());
        void* const first = g_first.Get();
        if (!first) return End(RV::Outcome::Invalid, "the host's own stain ended before the drill ended it");
        E::DestroyActor(first);
        Say(kEndedAt, g_places.front());
        return Go(4);
    }
    case 4: {
        const uint32_t gone = Heard(kGone);
        if (gone == kNone) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 did not answer for the ended stain");
            return;
        }
        if (!gone) return End(RV::Outcome::Fail, "the stain the host ended still stands on slot 1");
        return End(RV::Outcome::Pass, "slot 1 holds each of the host's %zu stains once, and lost the one the host ended",
                   g_places.size());
    }
    default:
        return;
    }
}

void ClientTick() {
    if (g_step == 0) {
        if (coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
            Heard(kAllSaid) != kNone)
            Go(1);
        return;
    }
    if (g_step == 1) {
        g_places.clear();
        Heard(kStainAt, &g_places);
        const std::vector<Stain> stains = Stains();
        uint32_t held = 0;
        for (const uint32_t place : g_places) held += CountAt(stains, place) == 1 ? 1 : 0;
        if (held < Heard(kAllSaid) && !Past(kLookMs)) return;
        UE_LOGI("[OIL-DRILL] [C] %zu stain(s) here, exactly one at %u of the host's %zu places", stains.size(), held,
                g_places.size());
        Say(kHeld, held);
        return Go(2);
    }
    if (g_step == 2 && Heard(kEndedAt) != kNone) return Go(3);
    if (g_step == 3) {
        const bool gone = CountAt(Stains(), Heard(kEndedAt)) == 0;
        if (!gone && !Past(kLookMs)) return;
        Say(kGone, gone ? 1 : 0);
        Go(4);
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kOil);
        Go(0);
    }
    if (Heard(kEnded) != kNone) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::oil_drill
