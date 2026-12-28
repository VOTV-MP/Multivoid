// coop/dev/float_drill.cpp -- see coop/dev/float_drill.h.
//
// The props' poses ride the drive stream, so slot 1 looks for a while before it answers short. A bound only says INVALID.

#include "coop/dev/float_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/teleport_client.h"
#include "coop/props/active_drive.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/ariral_float_sync.h"
#include "coop/world/event_fire_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::float_drill {
namespace {

namespace AF = coop::ariral_float_sync;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "float";
enum class Arm : uint8_t { Off, Live, Join };

// Host to slot 1, twice (the props aloft, then at rest): kEid, kX, kY, kZ per prop, then kSaid with how many in all. Slot 1
// answers each kSaid with kHeld (how many of its copies are there) and kShow (whether its show is on).
constexpr uint32_t kEnded = 1, kEid = 2, kX = 3, kY = 4, kZ = 5, kSaid = 6, kHeld = 7, kShow = 8;
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr int32_t  kZero = 0x800000;       // a coordinate in cm crosses in 24 bits, from here
constexpr uint64_t kBoundMs = 420000;
constexpr uint64_t kRefireMs = 8000;       // past the 5 s the trigger waits before it shows
constexpr uint64_t kLookMs = 5000;
constexpr float kRisenCm = 150.f;          // a prop that rose this far is told
constexpr float kAloftCm = 75.f;           // half the rise: a copy left on the floor is farther from the host's
constexpr float kRestCm = 30.f;
constexpr uint64_t kSettleMs = 45000;      // every fall and roll is over well within it
constexpr uint64_t kStuckMs = 10000;       // twice the rest a dropped prop is given
constexpr size_t kWant = 3, kMost = 8;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_guestIn = false;
int g_step = 0;
uint32_t g_markBase = 0;
uint64_t g_stepAt = 0, g_firedAt = 0, g_overAt = 0;

struct Riser {
    ue_wrap::CachedObjRef prop;
    uint32_t eid = 0;
    float fromZ = 0.f;
    bool told = false;
};
std::vector<Riser> g_risers;   // HOST
size_t g_aloft = 0, g_atRest = 0;

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::float_drill);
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
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kFloat, token);
    else DM::Send(*g_session, DM::Tag::kFloat, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

// Every value said with `word`, in order.
std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kFloat) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kFloat, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

uint32_t Coord(float cm) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(cm)) + kZero); }
float Cm(uint32_t v) { return static_cast<float>(static_cast<int32_t>(v) - kZero); }

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// The event, by the host's own fire. The float's length is the trigger's: a joiner needs it to outlast its join.
bool RunFloat() {
    g_firedAt = ::GetTickCount64();
    void* one[1] = {};
    static R::InstanceOffset sDuration{L"duration"};
    if (ue_wrap::world_instances::Find(L"trigger_agrav_C", one, 1) > 0 && one[0]) {
        const int32_t off = sDuration.Of(one[0]);
        if (off >= 0) {
            float* const duration = reinterpret_cast<float*>(static_cast<uint8_t*>(one[0]) + off);
            UE_LOGI("[FLOAT-DRILL] [H] the level's trigger floats for %.0f s", *duration);
            *duration = CurrentArm() == Arm::Join ? 240.f : 60.f;
        }
    } else {
        UE_LOGI("[FLOAT-DRILL] [H] the level holds no trigger yet");
    }
    return coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::RunEvent, L"agrav", L"None");
}

// Every prop the float lifts, noted from where it was first seen lifted.
void NoteLifted() {
    for (void* const prop : AF::dev::Lifted()) {
        ue_wrap::FVector at{};
        const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
        if (eid == coop::element::kInvalidId || eid == 0u) continue;
        if (std::any_of(g_risers.begin(), g_risers.end(), [eid](const Riser& r) { return r.eid == eid; })) continue;
        if (!E::TryGetActorLocation(prop, at)) continue;
        g_risers.emplace_back();
        g_risers.back().prop.Set(prop);
        g_risers.back().eid = static_cast<uint32_t>(eid);
        g_risers.back().fromZ = at.Z;
    }
}

size_t Risen() {
    size_t n = 0;
    for (const Riser& r : g_risers) {
        ue_wrap::FVector at{};
        void* const prop = r.prop.Get();
        n += prop && E::TryGetActorLocation(prop, at) && at.Z - r.fromZ >= kRisenCm ? 1 : 0;
    }
    return n;
}

// The lifted props that have lain still a while and are streamed yet. A computer part that woke is not the float's: main
// follows it until it sleeps.
size_t Stuck() {
    namespace PD = coop::prop_drive_host;
    size_t n = 0;
    for (const Riser& r : g_risers) {
        PD::CoastCause cause{};
        const uint64_t since = PD::CoastRestSince(r.eid);
        if (!since || !PD::OpenCoastCause(r.eid, cause) || cause == PD::CoastCause::Woken) continue;
        if (coop::active_drive::NowMs() - since < kStuckMs) continue;
        if (++n <= 5) UE_LOGI("[FLOAT-DRILL] [H] eid=%u lies still and is streamed yet", r.eid);
    }
    return n;
}

void TellOne(const Riser& r, const char* when) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(r.prop.Get(), at)) return;
    Say(kEid, r.eid);
    Say(kX, Coord(at.X));
    Say(kY, Coord(at.Y));
    Say(kZ, Coord(at.Z));
    UE_LOGI("[FLOAT-DRILL] [H] eid=%u %s at (%.0f,%.0f,%.0f), %.0f cm above its start", r.eid, when, at.X, at.Y, at.Z,
            at.Z - r.fromZ);
}

void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || (CurrentArm() == Arm::Live && !GuestIn(s))) return;
        if (CurrentArm() == Arm::Join && s.IsSlotWorldReady(1))
            return End(RV::Outcome::Invalid, "slot 1 was in the world before the float");
        // The event waits for a player inside the base.
        void* const mine = coop::players::Registry::Get().Local();
        if (!mine) return;
        const auto bed = coop::shelter_spot::Choose(mine);
        if (bed.kind != coop::shelter_spot::Kind::Bed ||
            !coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "the host could not be put in the base");
        if (!RunFloat()) return End(RV::Outcome::Invalid, "the event did not run");
        return Go(1);
    }
    case 1: {
        NoteLifted();
        const size_t risen = Risen();
        // A fire in a session's first frames is dropped: asked for again while nothing has begun.
        if (g_risers.empty() && !AF::dev::Showing() && ::GetTickCount64() - g_firedAt > kRefireMs) RunFloat();
        if (!g_guestIn && GuestIn(s)) {
            g_guestIn = true;
            UE_LOGI("[FLOAT-DRILL] [H] slot 1 is in: %zu prop(s) lifted so far, %zu risen", g_risers.size(), risen);
            if (CurrentArm() == Arm::Join && risen < kWant)
                return End(RV::Outcome::Invalid, "slot 1 was in before %zu props had risen", kWant);
        }
        if (risen < kWant || !GuestIn(s)) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "%zu prop(s) lifted, %zu risen, slot 1 in: %d", g_risers.size(), risen, GuestIn(s) ? 1 : 0);
            return;
        }
        if (!AF::dev::Showing()) return End(RV::Outcome::Invalid, "the host's own show is not on");
        for (Riser& r : g_risers) {
            ue_wrap::FVector at{};
            void* const prop = r.prop.Get();
            if (g_aloft == kMost || !prop || !E::TryGetActorLocation(prop, at) || at.Z - r.fromZ < kRisenCm) continue;
            TellOne(r, "is aloft");
            r.told = true;
            ++g_aloft;
        }
        Say(kSaid, static_cast<uint32_t>(g_aloft));
        return Go(2);
    }
    case 2: {
        const auto held = Heard(kHeld), show = Heard(kShow);
        if (held.empty() || show.empty()) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 did not answer for the props aloft");
            return;
        }
        if (held[0] != g_aloft || !show[0])
            return End(RV::Outcome::Fail, "slot 1 holds %u of %zu floating props where the host's are, its show is %s", held[0],
                       g_aloft, show[0] ? "on" : "off");
        return Go(3);
    }
    case 3: {
        NoteLifted();
        if (!AF::dev::Lifted().empty() || AF::dev::Showing()) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "the float did not end here");
            return;
        }
        if (!g_overAt) g_overAt = ::GetTickCount64();
        if (::GetTickCount64() - g_overAt < kSettleMs) return;
        const size_t stuck = Stuck();
        UE_LOGI("[FLOAT-DRILL] [H] of %zu prop(s) lifted, %zu lie still and are streamed yet; %zu coast here in all", g_risers.size(),
                stuck, coop::prop_drive_host::CoastingCount());
        if (stuck)
            return End(RV::Outcome::Fail, "%zu of %zu lifted props lie still and are streamed yet, %llu s after the float", stuck,
                       g_risers.size(), static_cast<unsigned long long>(kSettleMs / 1000));
        for (const Riser& r : g_risers) {
            // One that swings or rolls yet is streamed, and has no rest to compare.
            if (!r.told || !r.prop.Get() || coop::prop_drive_host::IsDriven(r.prop.Get())) continue;
            TellOne(r, "rests");
            ++g_atRest;
        }
        if (!g_atRest) return End(RV::Outcome::Invalid, "no prop it told of came to rest");
        Say(kSaid, static_cast<uint32_t>(g_atRest));
        return Go(4);
    }
    case 4: {
        const auto held = Heard(kHeld), show = Heard(kShow);
        if (held.size() < 2 || show.size() < 2) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 did not answer for the props at rest");
            return;
        }
        if (held[1] != g_atRest || show[1])
            return End(RV::Outcome::Fail, "slot 1 holds %u of %zu props where the host's came to rest, its show is %s", held[1],
                       g_atRest, show[1] ? "still on" : "over");
        return End(RV::Outcome::Pass, "slot 1 had %zu props aloft and %zu at rest where the host's were, and the show from begin to end",
                   g_aloft, g_atRest);
    }
    default:
        return;
    }
}

// Slot 1's copies at the places told since `from`, within `slackCm`.
uint32_t CountHeld(size_t from, size_t n, float slackCm, bool log) {
    const auto eids = Heard(kEid), xs = Heard(kX), ys = Heard(kY), zs = Heard(kZ);
    uint32_t held = 0;
    for (size_t i = from; i < from + n && i < zs.size(); ++i) {
        ue_wrap::FVector at{};
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(eids[i]));
        const bool has = copy && E::TryGetActorLocation(copy, at);
        const float dx = at.X - Cm(xs[i]), dy = at.Y - Cm(ys[i]), dz = at.Z - Cm(zs[i]);
        const float off = std::sqrt(dx * dx + dy * dy + dz * dz);
        held += has && off <= slackCm ? 1 : 0;
        if (log) UE_LOGI("[FLOAT-DRILL] [C] eid=%u here=%d, %.0f cm from the host's (%.0f in height)", eids[i], has ? 1 : 0, off, dz);
    }
    return held;
}

void ClientTick() {
    const auto said = Heard(kSaid);
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    if (g_step == 0 && said.size() >= 1) return Go(1);
    if (g_step == 2 && said.size() >= 2) return Go(3);
    if (g_step != 1 && g_step != 3) return;
    const bool rest = g_step == 3;
    const size_t from = rest ? said[0] : 0, n = said[rest ? 1 : 0];
    const float slack = rest ? kRestCm : kAloftCm;
    const bool show = AF::dev::Showing();
    if ((CountHeld(from, n, slack, false) < n || show == rest) && !Past(kLookMs)) return;
    const uint32_t held = CountHeld(from, n, slack, true);
    Say(kHeld, held);
    Say(kShow, show ? 1 : 0);
    Go(g_step + 1);
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kFloat);
        Go(0);
    }
    if (!Heard(kEnded).empty()) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::float_drill
