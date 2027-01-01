// coop/dev/ride_drill.cpp -- see coop/dev/ride_drill.h.
//
// Slot 1 speaks only of a copy that has stood still, so the host compares two rests. The host latches the first tick its
// copy is there and says so; slot 1 lets go once it has heard it, or its row has carried the rest kBeats times, or it has no
// row, and says done once its row has ended. A FAIL of a rest is decided on that word, behind the row's End; a bound only
// says INVALID.
//
// The sled is the host's first: it sits on it, its own claim stands as a row, it gets off, and at the next ride pass the row
// must be let go, or slot 1 could never claim the sled. A row still claimed there is a FAIL at once.
//
// The hung seat does not come to rest of itself: slot 1 sits on it while the host still coasts it, so its claim has to take
// that row over. A claim refused as host_authored is a FAIL the moment it is answered, and so is a ride pass that sent no
// claim; any other refusal is INVALID under its name, out_of_reach excepted, after which the claim is sent again. A coast
// that had ended first is INVALID, since nothing was taken over.

#include "coop/dev/ride_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/list_knob.h"
#include "coop/dev/drill_fails.h"  // a red run's failed cases
#include "coop/dev/drill_ground.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/director/director.h"     // LookAt
#include "coop/dev/director/stand_check.h"  // CheckedStand
#include "coop/element/registry.h"
#include "coop/net/protocol.h"            // PropSyncRefusal
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"   // BodyAsleepForEnd, EndsBesidePlayer: the rest rule's own two tests
#include "coop/props/prop_drive_rules.h"  // MovedPastEps
#include "coop/props/prop_drive_stream.h"  // IsParked: the host's stream still moves a copy
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/prop_syncer.h"
#include "coop/props/ride_claim.h"         // BeamHeld
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv_passenger_seat.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::ride_drill {
namespace {

namespace DG = coop::dev::drill_ground;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace PS = ue_wrap::atv_passenger_seat;   // the player's own sit, on any actor with a sit box

constexpr const char* kTag = "ride";
enum class Arm : uint8_t { Off, Ride, Beam, All };

// Host to slot 1: kEid, one per prop; kSeen, its copy is where slot 1's last rest said. Slot 1 to the host, per rest: kX,
// kY, kZ, kYaw, then kRest with how far (cm, or degrees for the swivel seat) its own copy had moved, and kDone once it has
// let go and its row has ended; kOutlived before that kDone when the row did not end; kStuck with a step when it could not
// go on; kOther with the element id of what its beam holds in the box's place (0 for no prop). Of the hung seat: kRefused,
// its claim over the coast was refused; kLate, the coast had ended before it could sit; kUnclaimed, it sits and claimed
// nothing; kDenied with the PropSyncRefusal its claim met, or 0 when it was neither granted nor refused.
constexpr uint32_t kEnded = 1, kEid = 2, kX = 3, kY = 4, kZ = 5, kYaw = 6, kRest = 7, kStuck = 8, kSeen = 9, kDone = 10, kOutlived = 11,
                   kOther = 12, kRefused = 13, kLate = 14, kUnclaimed = 15, kDenied = 16;
constexpr int32_t  kZero = 0x800000;       // a coordinate in cm crosses in 24 bits, from here
constexpr uint64_t kBoundMs = 240000;
constexpr uint64_t kGuestBoundMs = 40000;
constexpr uint32_t kBeats = 5;             // a still row says its pose about once a second
constexpr uint64_t kDriveMs = 3000;
constexpr uint64_t kStillMs = 1500;
constexpr float kSlackCm = 15.f, kSlackDeg = 10.f;
constexpr float kMoved = 60.f;             // slot 1's own copy must have gone this far, or turned this much
constexpr float kBeamCm = 1500.f;          // past a hand's reach and all the host adds to it
constexpr float kSwayCm = 15.f, kSwayDeg = 5.f;   // a box in the beam, or a hung seat sat on, is at rest within these
constexpr float kBeamSlackCm = 40.f;
constexpr float kHangCm = 60.f;
constexpr float kShoveCmS = 100.f;         // a sled slides by its keys on snow alone: the drill slides it, as a slope would
constexpr int   kSpotTries = 8;            // the box's spots asked for one whose stand and beam line are clear
constexpr float kEyeUp = 64.f, kBoxUp = 30.f;   // the camera over the capsule's centre; the box's centre over the floor

struct Case {
    const wchar_t* cls;
    const wchar_t* key;   // the prop's own key handler
    const char* name;
    bool turns;
    bool hangs;
};
constexpr Case kRides[] = {{L"prop_sled_C", L"MoveForward", "sled", false, false},
                           {L"prop_sitSwingSeat_C", L"MoveForward", "swing seat", false, true},
                           {L"prop_seat_C", L"Right", "swivel seat", true, false}};
constexpr Case kBox = {L"prop_box_C", nullptr, "box", false, false};

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false;
int g_step = 0;
size_t g_case = 0, g_rests = 0, g_caseRests = 0;
coop::dev::DrillFails g_fails;  // HOST, a red: the cases it has failed
uint32_t g_markBase = 0;
uint64_t g_stepAt = 0, g_stillAt = 0;
ue_wrap::CachedObjRef g_prop;
ue_wrap::FVector g_from{}, g_stillLoc{}, g_spot{}, g_stand{};
std::vector<ue_wrap::FVector> g_taken;   // HOST: the spots this case has refused. An earlier case's prop is gone, so its ground is free
ue_wrap::FRotator g_fromRot{};
float g_turned = 0.f, g_lastYaw = 0.f;
bool g_matched = false;          // HOST: its copy has been at slot 1's last rest
bool g_holding = false;          // SLOT 1: it sits on the prop, or its beam holds it
int g_copyState = -1;            // SLOT 1: what SayCopy said last
uint32_t g_refusedBase[coop::net::kPropSyncRefusalCount] = {};   // SLOT 1: each refusal's count when it sat on the hung seat
uint32_t g_sentBase = 0;         // SLOT 1: the claims sent by then
uint32_t g_passBase = 0;         // the ride claim's passes when slot 1 sat on the hung seat; HOST: at its sit and get-off
bool g_hostRode = false;         // HOST: it has sat on the sled and got off, and its row was let go
int g_takeover = -1;             // HOST, the hung seat: slot 1's row was taken from the coast (1), opened after it (0)
bool g_coasting = false;         // HOST, the hung seat: the host coasted it at the last tick
size_t g_unclaimed = 0;          // HOST: the sits without a claim it has judged
size_t g_said = 0;               // SLOT 1: the rests it has said
uint32_t g_rowsAt = 0;           // SLOT 1: its row's count when it said the last one
uint32_t g_restRows = 0;         // SLOT 1: its row's count when the prop it let go of was found at rest
bool g_resting = false;          // SLOT 1: it is at rest at g_restLoc, and g_restRows holds
ue_wrap::FVector g_restLoc{};
ue_wrap::FRotator g_restRot{};
size_t g_outlived = 0;           // HOST: the outlived rows it has judged

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::ride_drill);
        return v == "ride" ? Arm::Ride : v == "beam" ? Arm::Beam : v == "all" ? Arm::All : Arm::Off;
    }();
    return arm;
}

// This case is the box in the beam: the beam arm's only one, the last of `all`.
bool Beam() { return CurrentArm() == Arm::Beam || (CurrentArm() == Arm::All && g_case == 3); }
const Case& Now() { return Beam() ? kBox : kRides[g_case]; }
size_t Cases() { return CurrentArm() == Arm::Beam ? 1 : CurrentArm() == Arm::All ? 4 : 3; }
size_t RestsPerCase() { return Beam() ? 2 : 1; }
bool GoingOn() { return coop::config::ResolveString(::coop::config_registry::rows::ride_red) != "off"; }
// Whether the host's own leg on the sled runs before slot 1's turn: not under the red that claims no ride.
bool HostRides() {
    return !Beam() && g_case == 0 && !g_hostRode &&
           !coop::config::ListHas(coop::config::ResolveString(::coop::config_registry::rows::ride_red), "ride");
}

void Go(int step) {
    g_step = step;
    g_stepAt = ::GetTickCount64();
    g_stillAt = 0;
}
bool Past(uint64_t ms) { return ::GetTickCount64() - g_stepAt > ms; }

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kRide, token);
    else DM::Send(*g_session, DM::Tag::kRide, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    if (g_fails.Any()) g_fails.Say(kTag);
    else RV::Say(kTag, o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kRide) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kRide, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

uint32_t Coord(float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::lround(v)) + kZero); }
float Back(uint32_t v) { return static_cast<float>(static_cast<int32_t>(v) - kZero); }

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void* Lay(const wchar_t* name, const ue_wrap::FVector& at) {
    namespace CR = ue_wrap::class_resolve;
    void* const cls = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate).cls;
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, rot) ? a : nullptr;
}

// Where slot 1 can stand kBeamCm from `spot` on one of its four sides (the director's own stand test) with an open line from
// its eye to the box.
bool BoxStand(void* walker, const ue_wrap::FVector& spot, ue_wrap::FVector& stand) {
    constexpr float kSides[4][2] = {{-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}, {1.f, 0.f}};
    for (const auto& side : kSides) {
        const char* why = "";
        ue_wrap::trace::Hit h;
        if (coop::director::CheckedStand(walker, {spot.X + side[0] * kBeamCm, spot.Y + side[1] * kBeamCm, spot.Z}, spot.Z, nullptr,
                                         &stand, &why)) {
            if (ue_wrap::trace::LineHitStatDyn(walker, {stand.X, stand.Y, stand.Z + kEyeUp}, {spot.X, spot.Y, spot.Z + kBoxUp}, &h) &&
                !h.blocked)
                return true;
            why = "the beam's line from it is not open";
        }
        UE_LOGI("[RIDE-DRILL] [H] spot (%.0f,%.0f): no stand %.0f cm from it at side (%.0f,%.0f): %s", spot.X, spot.Y, kBeamCm,
                side[0], side[1], why);
    }
    return false;
}

// This case's ground: open, and for the box one slot 1 can reach by its beam.
bool TakeSpot(void* me, const ue_wrap::FVector& around) {
    for (int i = 0; i < kSpotTries; ++i) {
        if (!DG::FindSpot(me, around, 300.f, Now().cls, 1000.f, "RIDE-DRILL", g_spot, g_taken.data(),
                          static_cast<int>(g_taken.size())))
            return false;
        g_taken.push_back(g_spot);
        if (!Beam()) {
            // Beside the seat, inside its cleared ground, and past the 1.5 m, counted from the body's middle, that would
            // end a new prop's coast: the hung seat is sat on while the host still coasts it.
            g_stand = {g_spot.X - 130.f, g_spot.Y, g_spot.Z + 100.f};
            return true;
        }
        if (BoxStand(me, g_spot, g_stand)) return true;
    }
    return false;
}

// HOST, the hung seat: whether the row slot 1 got was taken from the host's coast of it, or opened after that had ended.
void WatchCoast(void* prop) {
    const auto eid = static_cast<uint32_t>(coop::prop_element_tracker::GetPropElementIdForActor(prop));
    coop::prop_drive_host::CoastCause cause{};
    const bool coast = coop::prop_drive_host::OpenCoastCause(eid, cause);
    if (!coast && g_takeover < 0 && coop::prop_drive_host::IsDriven(prop)) {
        g_takeover = g_coasting ? 1 : 0;
        UE_LOGI("[RIDE-DRILL] [H] %s: slot 1's row is %s", Now().name,
                g_takeover ? "taken from the coast" : "opened after the coast had ended");
    }
    g_coasting = coast;
}

// HOST: a row of the host's own, held by a verb's claim, stands on `prop`.
bool HostRowClaimed(void* prop) {
    const auto eid = static_cast<uint32_t>(coop::prop_element_tracker::GetPropElementIdForActor(prop));
    coop::prop_drive_host::CoastCause cause{};
    return coop::prop_drive_host::IsDriven(prop) && !coop::prop_drive_host::OpenCoastCause(eid, cause) &&
           coop::prop_drive_host::ClientSyncerOf(eid) == 0;
}

// The player's own sit on `seat`; true when the game says it sits there.
bool SitOn(void* me, void* seat, const ue_wrap::FVector& at) {
    void* const box = DG::NearestOf(L"sitBox_C", at, 200.f);
    void* on = nullptr;
    return box && PS::Sit(me, seat, box, false) && E::ReadMainPlayerSittingOn(me, on) && on == seat;
}

// HOST: its own leg on the sled, ahead of slot 1's turn: it sits, its row stands claimed, it gets off, and the next ride
// pass must have let the row go.
void HostRideTick() {
    void* const me = coop::players::Registry::Get().Local();
    void* const prop = g_prop.Get();
    ue_wrap::FVector at{};
    if (!me || !prop || !E::TryGetActorLocation(prop, at) || Past(kBoundMs))
        return End(RV::Outcome::Invalid, "the host could not go on with its own ride of the %s, at its step %d", Now().name,
                   g_step);
    // It sits from beside the seat, its eye settled there. The game draws a line from a player's last eye place to its
    // present one and takes ground between them for a clip: sat from across the hill, the host was sent out of the world.
    if (g_step == 9) {
        if (!coop::teleport_client::ApplyLocally({g_stand.X, g_stand.Y, g_stand.Z, 0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "the host could not be brought to the %s", Now().name);
        return Go(10);
    }
    if (g_step == 10) {
        ue_wrap::FVector mine{}, eye{};
        if (!E::TryGetActorLocation(me, mine) || !E::ReadMainPlayerCameraLocation(me, eye) || DG::Dist(mine, at) > 300.f ||
            DG::Dist(mine, eye) > 150.f)
            return;
        if (!SitOn(me, prop, at)) return End(RV::Outcome::Invalid, "the host could not sit on the %s", Now().name);
        g_passBase = coop::ride_claim::Passes();
        return Go(11);
    }
    if (g_step == 11) {
        if (coop::ride_claim::Passes() == g_passBase) return;
        if (!HostRowClaimed(prop))
            return End(RV::Outcome::Invalid, "the host sat on the %s and no row of its own claim is open", Now().name);
        UE_LOGI("[RIDE-DRILL] [H] %s: the host sits on it, its row claimed", Now().name);
        PS::Unsit(me);
        g_passBase = coop::ride_claim::Passes();
        return Go(12);
    }
    void* on = nullptr;
    if (E::ReadMainPlayerSittingOn(me, on) && on == prop) {   // not off yet: the pass that counts comes after
        g_passBase = coop::ride_claim::Passes();
        return;
    }
    if (coop::ride_claim::Passes() == g_passBase) return;
    if (HostRowClaimed(prop)) return End(RV::Outcome::Fail, "the %s: the host's claim outlived its ride", Now().name);
    UE_LOGI("[RIDE-DRILL] [H] %s: the host is off it, its row let go", Now().name);
    g_hostRode = true;
    // Out of the way of slot 1's ride, on the seat's other side.
    if (!coop::teleport_client::ApplyLocally({g_spot.X + 250.f, g_spot.Y, g_spot.Z + 100.f, 0.f, 0.f, 0.f}))
        return End(RV::Outcome::Invalid, "the host could not step aside from the %s", Now().name);
    Go(2);
}

void HostTick(coop::net::Session& s) {
    if (Now().hangs && g_step >= 3 && g_prop.Get()) WatchCoast(g_prop.Get());
    if (!Heard(kRefused).empty())
        return End(RV::Outcome::Fail, "the %s: the host refused slot 1's claim over its own coast (host_authored)", Now().name);
    if (!Heard(kLate).empty())
        return End(RV::Outcome::Invalid, "the host's coast of the %s had ended before slot 1 could sit on it", Now().name);
    if (Heard(kUnclaimed).size() > g_unclaimed) {
        ++g_unclaimed;
        const char* const why = "slot 1 sat on it while the host drove it and claimed nothing";
        if (!GoingOn()) return End(RV::Outcome::Fail, "the %s: %s", Now().name, why);
        g_fails.Add(kTag, Now().name, why);
        if (++g_case < Cases()) return Go(0);
        return End(RV::Outcome::Fail, "the %s: %s", Now().name, why);
    }
    if (const auto other = Heard(kOther); !other.empty()) {
        void* const held = other[0] ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(other[0])) : nullptr;
        const std::wstring cls = held ? R::ClassNameOf(held) : std::wstring(L"no prop");
        return End(RV::Outcome::Invalid, "slot 1's beam holds %ls (eid %u), not the %s", cls.c_str(), other[0], Now().name);
    }
    if (const auto stuck = Heard(kStuck); !stuck.empty())
        return End(RV::Outcome::Invalid, "slot 1 could not go on with the %s, at its step %u", Now().name, stuck[0]);
    if (const auto denied = Heard(kDenied); !denied.empty()) {
        if (denied[0])
            return End(RV::Outcome::Invalid, "slot 1's claim of the %s was refused as %s", Now().name,
                       coop::prop_syncer::dev::RefusalName(static_cast<uint8_t>(denied[0])));
        return End(RV::Outcome::Invalid, "slot 1's claim of the %s was neither granted nor refused", Now().name);
    }
    if (g_step >= 9) return HostRideTick();
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || !GuestIn(s)) return;
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        // The earlier case's prop leaves every peer's world before this one's is laid.
        if (void* const earlier = g_prop.Get(); earlier && !E::DestroyActor(earlier))
            return End(RV::Outcome::Invalid, "the earlier case's prop did not leave");
        g_prop.Reset();
        g_taken.clear();
        if (!TakeSpot(me, at)) return End(RV::Outcome::Invalid, "no open ground near the host for the %s", Now().name);
        return Go(1);
    }
    case 1: {
        void* const prop = Lay(Now().cls, {g_spot.X, g_spot.Y, g_spot.Z + 40.f});
        if (!prop) return End(RV::Outcome::Invalid, "no %s could be laid", Now().name);
        g_prop.Set(prop);
        g_takeover = -1;
        g_coasting = false;
        return Go(2);
    }
    case 2: {
        const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(g_prop.Get());
        if (eid == coop::element::kInvalidId || eid == 0u || !Past(3000)) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "the %s got no element id", Now().name);
            return;
        }
        if (HostRides()) return Go(9);
        // Slot 1 stands beside a seat, or 15 m from the box, and turns to it itself.
        if (!coop::teleport_client::OrderToPose(s, 1, g_stand, {0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent to the %s", Now().name);
        UE_LOGI("[RIDE-DRILL] [H] %s eid=%u laid at (%.0f,%.0f,%.0f)", Now().name, static_cast<unsigned>(eid), g_spot.X, g_spot.Y, g_spot.Z);
        Say(kEid, static_cast<uint32_t>(eid));
        return Go(3);
    }
    case 3: {
        const auto rests = Heard(kRest);
        if (rests.size() <= g_rests) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 said no rest of the %s", Now().name);
            return;
        }
        if (static_cast<float>(rests[g_rests]) < kMoved)
            return End(RV::Outcome::Invalid, "slot 1's own %s moved only %u", Now().name, rests[g_rests]);
        g_matched = false;
        return Go(4);
    }
    case 4: {
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        void* const prop = g_prop.Get();
        const auto xs = Heard(kX), ys = Heard(kY), zs = Heard(kZ), yaws = Heard(kYaw);
        const bool here = prop && E::TryGetActorLocation(prop, at) && E::TryGetActorRotation(prop, rot);
        const float cm = DG::Dist(at, {Back(xs[g_rests]), Back(ys[g_rests]), Back(zs[g_rests])});
        const float deg = std::fabs(ue_wrap::NormalizeAxis(rot.Yaw - Back(yaws[g_rests])));
        const bool inBeam = Beam() && g_caseRests == 0;
        const bool ok = here && cm <= (inBeam ? kBeamSlackCm : kSlackCm) && deg <= kSlackDeg;
        if (ok && !g_matched) {
            g_matched = true;
            UE_LOGI("[RIDE-DRILL] [H] %s: the host's is %.0f cm and %.0f deg from slot 1's", Now().name, cm, deg);
            Say(kSeen);
        }
        if (Heard(kDone).size() <= g_rests) {
            if (Past(kBoundMs)) End(RV::Outcome::Invalid, "slot 1 never was done with the %s", Now().name);
            return;
        }
        if (Heard(kOutlived).size() > g_outlived) {
            g_outlived = Heard(kOutlived).size();
            const char* const why = "the row outlived its rest: still, awake, a player beside it, and no End";
            if (!GoingOn()) return End(RV::Outcome::Fail, "the %s: %s", Now().name, why);
            g_fails.Add(kTag, Now().name, why);
        }
        const uint32_t moved = Heard(kRest)[g_rests];
        const char* const when = inBeam ? "in the beam" : "at rest";
        if (!g_matched) {
            char why[256];
            std::snprintf(why, sizeof why,
                          "the host's %s %s was never where slot 1's was, which moved %u: now %.0f cm and %.0f deg off",
                          Now().name, when, moved, cm, deg);
            if (!GoingOn()) return End(RV::Outcome::Fail, "%s", why);
            g_fails.Add(kTag, Now().name, why);
        }
        if (Now().hangs && g_matched && g_takeover != 1)
            return End(RV::Outcome::Invalid, "the host's coast of the %s was not what slot 1's claim took over", Now().name);
        ++g_rests;
        if (++g_caseRests < RestsPerCase()) return Go(3);
        g_caseRests = 0;
        if (++g_case < Cases()) return Go(0);
        return End(RV::Outcome::Pass, "the host's copy was where slot 1 left it, %zu time(s)", g_rests);
    }
    default:
        return;
    }
}

// What slot 1's steps wait on, said at each change: whether the host's stream moves its copy, and whether it authors it.
void SayCopy(void* copy, bool atBound) {
    const bool driven = copy && coop::prop_drive_stream::IsParked(copy);
    const bool authored = copy && coop::prop_syncer::AuthorsActorHere(copy);
    const int state = (copy ? 4 : 0) | (driven ? 2 : 0) | (authored ? 1 : 0);
    if (!atBound && state == g_copyState) return;
    g_copyState = state;
    UE_LOGI("[RIDE-DRILL] [C] %s step %d%s: its copy %d, driven by the host %d, authored here %d", Now().name, g_step,
            atBound ? " at its bound" : "", copy ? 1 : 0, driven ? 1 : 0, authored ? 1 : 0);
}

// SLOT 1, on the hung seat: true once its claim over the coast is granted. A claim out waits for its answer; what the
// answer says, or a ride pass that sent none, is told to the host.
bool SeatClaimed(void* me, uint32_t eid) {
    namespace CS = coop::prop_syncer::dev;
    const CS::EntryState state = CS::EntryOf(eid).state;
    if (state != CS::EntryState::None) return state == CS::EntryState::Syncing;
    const auto reach = static_cast<uint8_t>(coop::net::PropSyncRefusal::OutOfReach);
    for (uint8_t why = 1; why < coop::net::kPropSyncRefusalCount; ++why) {
        if (why == reach || CS::RefusedBy(why) == g_refusedBase[why]) continue;
        UE_LOGW("[RIDE-DRILL] [C] %s: the claim was refused as %s", Now().name, CS::RefusalName(why));
        Say(kDenied, why);
        Go(99);
        return false;
    }
    // The host's puppet of slot 1 may not be beside the seat yet: the claim is sent again by itself.
    if (CS::RefusedBy(reach) != g_refusedBase[reach] || coop::ride_claim::Passes() == g_passBase) return false;
    if (CS::CountOf(CS::Count::ClaimsSent) != g_sentBase) {
        UE_LOGW("[RIDE-DRILL] [C] %s: claims were sent, and none of its own is open or refused", Now().name);
        Say(kDenied, 0);
        Go(99);
        return false;
    }
    UE_LOGW("[RIDE-DRILL] [C] %s: slot 1 sits on it and claimed nothing", Now().name);
    Say(kUnclaimed);
    PS::Unsit(me);
    g_holding = false;
    ++g_case;
    Go(0);
    return false;
}

// Slot 1 cannot go on: the host says so.
void Stuck(const char* what) {
    UE_LOGW("[RIDE-DRILL] [C] %s: %s", Now().name, what);
    Say(kStuck, static_cast<uint32_t>(g_step));
    Go(99);
}

bool CallOn(void* obj, const wchar_t* fnName, const bool* pressed, void* player) {
    void* const fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fnName) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    if (pressed && !f.Set<bool>(L"pressed", *pressed)) return false;
    if (player && !f.Set<void*>(L"player", player)) return false;
    return ue_wrap::Call(obj, f);
}

// How far its copy went, and how far round, since the case began; true once it has stood still for a while.
bool CameToRest(void* prop) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!E::TryGetActorLocation(prop, at) || !E::TryGetActorRotation(prop, rot)) return false;
    const float yaw = ue_wrap::NormalizeAxis(rot.Yaw - g_lastYaw);
    const bool sways = (Beam() || Now().hangs) && g_step == 4;   // a hung seat sways on under the rider sitting on it
    const bool still = g_stillAt && DG::Dist(at, g_stillLoc) < (sways ? kSwayCm : 1.f) && std::fabs(yaw) < (sways ? kSwayDeg : 1.f);
    if (still) return ::GetTickCount64() - g_stillAt > kStillMs;
    g_turned += std::fabs(yaw);
    g_lastYaw = rot.Yaw;
    g_stillLoc = at;
    g_stillAt = ::GetTickCount64();
    return false;
}

uint32_t Rows(uint32_t eid) { return coop::prop_syncer::dev::EntryOf(eid).rowsSent; }

void SayRest(void* prop) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    E::TryGetActorLocation(prop, at);
    E::TryGetActorRotation(prop, rot);
    const float moved = Now().turns ? g_turned : DG::Dist(at, g_from);
    UE_LOGI("[RIDE-DRILL] [C] %s still at (%.0f,%.0f,%.0f) yaw %.0f, moved %.0f", Now().name, at.X, at.Y, at.Z, rot.Yaw, moved);
    Say(kX, Coord(at.X));
    Say(kY, Coord(at.Y));
    Say(kZ, Coord(at.Z));
    Say(kYaw, Coord(rot.Yaw));
    Say(kRest, static_cast<uint32_t>(moved));
    g_from = at;
}

// Whether the row of the prop let go of has outlived its rest. A row goes out from a still body only after that step's
// rest test said no, so three rows sent since the prop was found at rest, unmoved by the row's own epsilons, with the body
// awake and the host's rule holding, are the row's own word that it stays open.
bool RowOutlived(void* prop, uint32_t eid) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!CameToRest(prop) || !E::TryGetActorLocation(prop, at) || !E::TryGetActorRotation(prop, rot)) {
        g_resting = false;
        return false;
    }
    if (!g_resting || coop::prop_drive_rules::MovedPastEps(at, rot, g_restLoc, g_restRot)) {
        g_resting = true;
        g_restRows = Rows(eid);
        g_restLoc = at;
        g_restRot = rot;
    }
    return Rows(eid) >= g_restRows + 3 && !coop::prop_drive_host::BodyAsleepForEnd(prop) &&
           coop::prop_drive_host::EndsBesidePlayer(prop, at);
}

// The view lifted to `pitch`, the bearing it has kept.
bool Lift(void* me, float pitch) {
    void* const controller = E::GetController(me);
    if (!controller) return false;
    const ue_wrap::FRotator view = E::GetControlRotation(controller);
    E::SetControlRotation(controller, {pitch, view.Yaw, 0.f});
    return true;
}

void ClientTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) return;
    const auto eids = Heard(kEid);
    void* const me = coop::players::Registry::Get().Local();
    if (!me || g_step == 99 || g_case >= Cases()) return;
    const bool beam = Beam();
    if (g_step > 0 && Past(kGuestBoundMs)) {
        SayCopy(g_step == 1 ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eids[g_case])) : g_prop.Get(), true);
        return Stuck("no way on in time");
    }
    const bool down = true, up = false;
    void* const prop = g_prop.Get();
    if (g_step > 1 && !prop) return Stuck("its copy is gone");
    if (g_step > 1) SayCopy(prop, false);
    const auto hostAuthored = static_cast<uint8_t>(coop::net::PropSyncRefusal::HostAuthored);
    if (g_holding && !beam && Now().hangs && coop::prop_syncer::dev::RefusedBy(hostAuthored) > g_refusedBase[hostAuthored]) {
        UE_LOGW("[RIDE-DRILL] [C] %s: the host refused the claim as host_authored, its stream %d on slot 1's copy", Now().name,
                coop::prop_drive_stream::IsParked(prop) ? 1 : 0);
        Say(kRefused);
        Go(99);
        return;
    }
    switch (g_step) {
    case 0:
        if (eids.size() > g_case) Go(1);
        return;
    case 1: {   // its copy is here and slot 1 stands by it
        void* const copy = coop::element::LivePropActor(static_cast<coop::element::ElementId>(eids[g_case]));
        ue_wrap::FVector at{}, mine{};
        // The hung seat waits for no time: it is sat on the moment slot 1 stands by it, while the host's stream drives it.
        const bool hung = !beam && Now().hangs;
        if (!copy || (!hung && !Past(4000)) || !E::TryGetActorLocation(copy, at) || !E::TryGetActorLocation(me, mine)) return;
        if (DG::Dist(at, mine) > (beam ? kBeamCm + 200.f : 300.f)) return;
        SayCopy(copy, false);
        const bool driven = coop::prop_drive_stream::IsParked(copy);
        if (hung && !driven) {
            UE_LOGW("[RIDE-DRILL] [C] %s: the host's stream has left its copy before slot 1 could sit", Now().name);
            Say(kLate);
            Go(99);
            return;
        }
        if (!beam && !hung && driven) return;   // every other seat is sat on once the host's coast of it has ended
        if (hung) {   // what the claim's answer is read against, from before the sit
            namespace CS = coop::prop_syncer::dev;
            for (uint8_t why = 0; why < coop::net::kPropSyncRefusalCount; ++why) g_refusedBase[why] = CS::RefusedBy(why);
            g_sentBase = CS::CountOf(CS::Count::ClaimsSent);
            g_passBase = coop::ride_claim::Passes();
        }
        g_prop.Set(copy);
        g_from = at;
        g_turned = 0.f;
        E::TryGetActorRotation(copy, g_fromRot);
        g_lastYaw = g_fromRot.Yaw;
        if (beam) {
            ue_wrap::FVector centre{}, extent{};
            void* const controller = E::GetController(me);
            if (!controller || !E::GetActorBounds(copy, true, centre, extent)) return Stuck("its bounds did not read");
            if (!coop::dev::drill_hand::TakeIntoHandNow(L"physgun", L"prop_physgun_C")) return Stuck("no physgun in its hand");
            E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), centre));
        } else {
            // A swing hangs: with its seat on the ground the sit's own trace strikes the floor. It is sat on from a lift.
            if (Now().hangs) E::SetActorLocation(copy, {at.X, at.Y, at.Z + kHangCm});
            if (!SitOn(me, copy, at)) {
                void* const box = DG::NearestOf(L"sitBox_C", at, 200.f);
                void* on = nullptr;
                ue_wrap::FVector place{};
                if (box) E::TryGetActorLocation(box, place);
                E::ReadMainPlayerSittingOn(me, on);
                UE_LOGI("[RIDE-DRILL] [C] sit box %d at (%.0f,%.0f,%.0f), the %s at (%.0f,%.0f,%.0f) pitch %.0f roll %.0f, slot 1 at "
                        "(%.0f,%.0f,%.0f), on it %d, on another %d", box ? 1 : 0, place.X, place.Y, place.Z, Now().name, at.X, at.Y,
                        at.Z, g_fromRot.Pitch, g_fromRot.Roll, mine.X, mine.Y, mine.Z, on == copy ? 1 : 0,
                        on && on != copy ? 1 : 0);
                return Stuck("the sit was refused");
            }
        }
        g_holding = true;
        return Go(2);
    }
    case 2: {
        if (!beam && Now().hangs && !SeatClaimed(me, eids[g_case])) return;
        if (!Past(1500)) return;
        if (!CallOn(beam ? coop::hand_item::LocalHandActor() : prop, beam ? L"playerHandUse_LMB" : Now().key, beam ? nullptr : &down,
                    beam ? me : nullptr))
            return Stuck("the key did not run");
        return Go(3);
    }
    case 3: {
        ue_wrap::FVector at{};
        if (beam && !Past(500)) return;
        if (beam) {
            // What the beam took is asked before the lift: a prop behind the box is not the box.
            void* const held = coop::ride_claim::BeamHeld(coop::hand_item::LocalHandActor());
            if (held != prop) {
                const auto eid = held ? coop::element::Registry::Get().EidForActor(held) : coop::element::kInvalidId;
                const uint32_t id = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
                const std::wstring cls = held ? R::ClassNameOf(held) : std::wstring(L"no prop");
                UE_LOGW("[RIDE-DRILL] [C] the beam holds %ls (eid %u), not the %s", cls.c_str(), id, Now().name);
                Say(kOther, id);
                Go(99);
                return;
            }
        }
        if (beam && !Lift(me, 20.f)) return Stuck("the view did not turn");
        if (!beam && !Past(kDriveMs)) {
            if (!Now().turns) E::SetComponentLinearVelocity(ue_wrap::prop::GetStaticMesh(prop), kShoveCmS, 0.f, 0.f);
            CameToRest(prop);   // the turn is summed as it goes
            return;
        }
        if (!beam && !CallOn(prop, Now().key, &up, nullptr)) return Stuck("the key was not let go");
        return Go(4);
    }
    case 4:   // the box in the beam, or the ridden prop at rest, slot 1 still on it
    case 7:   // the box again, down after the beam
        if (!Past(1000) || !CameToRest(prop)) return;
        SayRest(prop);
        ++g_said;
        g_rowsAt = Rows(eids[g_case]);
        return Go(5);
    case 5: {   // the host looks at it: its word, or the rows that carried it, or no row to carry it
        const uint32_t rows = Rows(eids[g_case]);
        g_rowsAt = (std::min)(g_rowsAt, rows);
        if (Heard(kSeen).size() < g_said && coop::prop_syncer::AuthorsActorHere(prop) && rows < g_rowsAt + kBeats) return;
        if (g_holding && beam && !CallOn(coop::hand_item::LocalHandActor(), L"playerHandRelease_LMB", nullptr, me))
            return Stuck("the beam was not let go");
        if (g_holding && !beam) PS::Unsit(me);
        return Go(6);
    }
    case 6: {   // its row has ended: the End is ahead of this word on the ordered lane
        if (coop::prop_syncer::AuthorsActorHere(prop)) {
            if (!RowOutlived(prop, eids[g_case])) return;
            UE_LOGW("[RIDE-DRILL] [C] %s: its row beat on at rest, awake and beside a player", Now().name);
            Say(kOutlived);
        }
        g_resting = false;
        Say(kDone);
        const bool boxDown = beam && g_holding;
        g_holding = false;
        if (boxDown) return Go(7);
        ++g_case;
        return Go(0);
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kRide);
        Go(0);
    }
    if (!Heard(kEnded).empty()) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::ride_drill
