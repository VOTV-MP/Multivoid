// coop/dev/firetank_drill.cpp -- see coop/dev/firetank_drill.h.
//
// Every step waits on the game's own state on the host, or on a marker the other peer sent behind the lane's own message
// (one ordered stream). A bound only says INVALID; a FAIL is said where it is known.

#include "coop/dev/firetank_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/session.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::firetank_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowIgnite, "firetank_drill", L"mainPlayer_C", L"ignite", Declared);
constexpr int kTagIgnite = 0x46544449;  // 'FTDI'

constexpr const char* kTag = "firetank";
constexpr const wchar_t* kTank = L"firetank_C";
constexpr const wchar_t* kBox  = L"firetankDeploy_C";
enum class Arm : uint8_t { Off, Live, Join };

// The words (tag kFiretank), in the top byte. Host to slot 1, with the element id: kBoxAt, kFlameAt (its flame is on, the
// lane's word is ahead on the stream), kBurnt (the flame reached slot 1's body); and kWalkX, kWalkY, kWalkZ, a place to
// walk to, a coordinate a word. Slot 1 answers kFall (its copy's height to fall from, in cm), kSeen (bit 0 its copy's
// flame is on, the Firetanks it has above it), kLit (how often it was set alight), kNoWalk (its walk failed). Either:
// kEnded.
constexpr uint32_t kEnded = 1, kBoxAt = 2, kFlameAt = 3, kBurnt = 4, kFall = 5, kSeen = 6, kLit = 7, kWalkX = 8,
                   kWalkY = 9, kWalkZ = 10, kNoWalk = 11;
constexpr uint32_t kNone = 0xFFFFFFFFu;
constexpr int32_t kCoordBias = 0x800000;  // a coordinate in cm, offset by half a word's 24 bits
constexpr uint64_t kBoundMs = 120000;
constexpr uint64_t kJoinBoundMs = 300000;  // slot 1 boots and loads within it
constexpr float kAwayCm = 15000.f, kDropCm = 6000.f, kFrontCm = 700.f, kLeastFallCm = 1000.f,
                kFootprintCm = 300.f, kWalkReachCm = 500.f;
constexpr int kWalkDeadlineS = 90;
constexpr uint64_t kAskGapMs = 2000;     // a driving Firetank does not start the walk anew at every tick

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;
int g_step = 0;
uint64_t g_stepAt = 0;
unsigned g_ignites = 0;       // of this machine's own player
uint32_t g_refusedAt = 0;     // HOST: the refused ignites as the flame came on
uint32_t g_height = 0;        // HOST: its box's height to fall from, in cm
ue_wrap::FVector g_spot{};    // HOST: where the box went down
ue_wrap::FVector g_askedTo{};  // HOST: the place slot 1 was last asked to walk to
bool g_asked = false;
uint64_t g_askedAt = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;  // CLIENT: the walk in flight
ue_wrap::FVector g_walkTo{};  // CLIENT: the place asked for
bool g_walkWanted = false;
uint32_t g_walkRead = 0;      // CLIENT: the markers read for a place

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::firetank_drill);
        return v == "live" ? Arm::Live : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

uint64_t Now() { return ::GetTickCount64(); }
void Go(int step) {
    g_step = step;
    g_stepAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[480];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[FIRETANK-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kFiretank, token);
    else DM::Send(*g_session, DM::Tag::kFiretank, token);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char buf[480];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
    if (g_session) Say(kEnded);
    g_ended = true;
}

bool Late(const char* what, uint64_t boundMs = kBoundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    End(RV::Outcome::Invalid, "%s did not come within %llu s", what, static_cast<unsigned long long>(boundMs / 1000));
    return true;
}

uint32_t Coord(float cm) { return static_cast<uint32_t>(static_cast<int32_t>(cm) + kCoordBias) & 0xFFFFFFu; }
float Cm(uint32_t value) { return static_cast<float>(static_cast<int32_t>(value) - kCoordBias); }
float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y));
}

// The value the other peer said with `word`, or kNone.
uint32_t Heard(uint32_t word) {
    const uint32_t n = DM::Count(DM::Tag::kFiretank) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kFiretank, g_markBase + k);
        if ((t >> 24) == word) return t & 0xFFFFFFu;
    }
    return kNone;
}

void* One(const wchar_t* cls) {
    void* one[1] = {};
    return ue_wrap::world_instances::Find(cls, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

uint32_t Tanks() {
    void* found[8];
    const int32_t n = ue_wrap::world_instances::Find(kTank, found, 8);
    uint32_t live = 0;
    for (int32_t i = 0; i < n; ++i) live += found[i] && R::IsLive(found[i]) ? 1 : 0;
    return live;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId e = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
}

void* Member(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* const v = off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off);
    return v && R::IsLive(v) ? v : nullptr;
}

// Whether the Firetank's flame is seen: its effect component runs.
bool FlameSeen(void* tank) {
    bool on = false;
    void* const effect = Member(Member(tank, L"flamethrowerComponent"), L"eff_flamethrower");
    return effect && ue_wrap::component_calls::IsActive(effect, on) && on;
}

bool LightFlame(void* tank) {
    void* const flame = Member(tank, L"flamethrowerComponent");
    ue_wrap::ParamFrame f(flame ? R::FindDispatchFunctionCached(R::ClassOf(flame), L"Activate") : nullptr);
    return f.valid() && f.Set<bool>(L"bNewActive", true) && ue_wrap::Call(flame, f);
}

// The game's own mark of a stunned Firetank: its fire and its sight pass by, so a flame lit by hand stays lit.
bool Stun(void* tank) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(tank), L"damaged", off, mask) || off < 0) return false;
    static_cast<uint8_t*>(tank)[off] |= mask;
    return true;
}

uint32_t FallHeight(void* box) {
    const int32_t off = box ? R::FindPropertyOffset(R::ClassOf(box), L"locStart") : -1;
    ue_wrap::FVector v{};
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(box) + off, sizeof(v));
    return std::isfinite(v.Z) && v.Z > 0.f ? static_cast<uint32_t>(v.Z) : 0u;
}

sg::Verdict OnIgnite(const sg::Call& c) {
    if (coop::players::Registry::Get().IsLocal(c.object)) ++g_ignites;
    return sg::Verdict::Run;
}

// ---- HOST ----
void* SpawnAway(const wchar_t* name, float up) {
    const auto cls = ue_wrap::class_resolve::ResolveClass(name, coop::world_actor_sync::WorldActorFamily(),
                                                          ue_wrap::class_resolve::Load::Immediate);
    void* const mine = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!cls.cls || !mine || !E::TryGetActorLocation(mine, at)) return nullptr;
    return E::SpawnActor(cls.cls, {at.X + kAwayCm, at.Y, at.Z + up});
}

// The box goes down on level open ground by slot 1, and the host to the base bed, so its Firetank finds slot 1 alone.
bool DropBox() {
    void* const mine = coop::players::Registry::Get().Local();
    coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(1);
    ue_wrap::FVector by{}, at{};
    if (!mine || !puppet || !puppet->valid() || !E::TryGetActorLocation(puppet->actor(), by) ||
        !coop::dev::drill_ground::FindSpot(mine, by, kFootprintCm, kTank, kFrontCm, "FIRETANK-DRILL", at))
        return false;
    const auto bed = coop::shelter_spot::Choose(mine);
    if (bed.kind != coop::shelter_spot::Kind::Bed ||
        !coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f}))
        return false;
    g_spot = at;
    Fact("the box goes to (%.0f, %.0f, %.0f) and the host to its bed at (%.0f, %.0f, %.0f)", at.X, at.Y, at.Z, bed.x, bed.y,
         bed.z);
    const auto cls = ue_wrap::class_resolve::ResolveClass(kBox, coop::world_actor_sync::WorldActorFamily(),
                                                          ue_wrap::class_resolve::Load::Immediate);
    return cls.cls && E::SpawnActor(cls.cls, {at.X, at.Y, at.Z + kDropCm});
}

bool Flag(void* tank, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(tank), name, off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(tank)[off] & mask) != 0;
}

// Slot 1 is asked to walk to the Firetank: first to where its box went down, then to where it stands once it has gone
// far from the place last asked. Nothing is asked while slot 1 stands near it.
void OrderGuest(void* tank) {
    coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(1);
    ue_wrap::FVector at{}, body{};
    if (!p || !p->valid() || !E::TryGetActorLocation(tank, at) || !E::TryGetActorLocation(p->actor(), body)) return;
    if (Flat(body, at) <= kFrontCm || Now() - g_askedAt < kAskGapMs) return;
    if (g_asked && Flat(at, g_askedTo) <= kFrontCm - kWalkReachCm) return;  // the walk asked for ends near enough
    g_askedAt = Now();
    g_askedTo = g_asked ? at : g_spot;
    g_asked = true;
    Say(kWalkX, Coord(g_askedTo.X));
    Say(kWalkY, Coord(g_askedTo.Y));
    Say(kWalkZ, Coord(g_askedTo.Z));
    const int32_t noticeOff = R::FindPropertyOffset(R::ClassOf(tank), L"notice");
    Fact("slot 1 asked to walk to (%.0f, %.0f, %.0f); the Firetank (%.0f, %.0f, %.0f), slot 1 (%.0f, %.0f, %.0f); "
         "active=%d damaged=%d notice=%.2f, it chases slot %d", g_askedTo.X, g_askedTo.Y, g_askedTo.Z, at.X, at.Y, at.Z,
         body.X, body.Y, body.Z, Flag(tank, L"active") ? 1 : 0, Flag(tank, L"damaged") ? 1 : 0,
         noticeOff < 0 ? -1.f : *reinterpret_cast<const float*>(static_cast<const uint8_t*>(tank) + noticeOff),
         static_cast<int>(coop::players::Registry::Get().PeerIdOfActor(Member(tank, L"chasing"))));
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void JudgeSeen(uint32_t seen, bool last) {
    const bool on = (seen & 1u) != 0;
    const uint32_t tanks = seen >> 1;
    if (!on || tanks != 1)
        return End(RV::Outcome::Fail, "the host's one Firetank has its flame on: slot 1 has %u and the flame is %s", tanks,
                   on ? "on" : "off");
    if (last) return End(RV::Outcome::Pass, "a Firetank that stood before the join is on slot 1 once, its flame on");
    Go(6);
}

void HostJoin(coop::net::Session& s) {
    switch (g_step) {
    case 0:  // the Firetank stands before slot 1 is in, and no element is made for it at its birth
        if (!coop::host_world_settle::Settled()) return;
        if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in the world before the Firetank stood");
        if (!SpawnAway(kTank, 200.f)) return End(RV::Outcome::Invalid, "the host bore no Firetank");
        return Go(1);
    case 1: {
        void* const tank = One(kTank);
        if (!tank) return void(Late("the host's Firetank"));
        if (!Stun(tank) || !LightFlame(tank)) return End(RV::Outcome::Invalid, "the host's flame did not light");
        if (EidOf(tank)) return End(RV::Outcome::Invalid, "the birth catch enrolled the Firetank");
        return Go(2);
    }
    case 2: {
        if (!GuestIn(s)) return void(Late("slot 1 in the world", kJoinBoundMs));
        void* const tank = One(kTank);
        if (!tank || !FlameSeen(tank)) return End(RV::Outcome::Invalid, "the host's flame went out before the look");
        const uint32_t eid = EidOf(tank);
        if (!eid) return End(RV::Outcome::Fail, "slot 1 is in and the host's Firetank is on no lane");
        Say(kFlameAt, eid);
        return Go(3);
    }
    case 3: {
        const uint32_t seen = Heard(kSeen);
        if (seen == kNone) return void(Late("slot 1's look at the Firetank"));
        return JudgeSeen(seen, /*last=*/true);
    }
    default:
        return;
    }
}

void HostLive(coop::net::Session& s) {
    if (Heard(kNoWalk) != kNone) return End(RV::Outcome::Invalid, "slot 1's walk to the Firetank failed");
    switch (g_step) {
    case 0:
        if (!coop::host_world_settle::Settled() || !GuestIn(s))
            return void(Late("the host's world and slot 1's in it", kJoinBoundMs));
        if (!DropBox()) return End(RV::Outcome::Invalid, "no level ground by slot 1, no base bed, or no box");
        return Go(1);
    case 1: {
        void* const box = One(kBox);
        if (!box || !EidOf(box)) return void(Late("the host's box on the lane"));
        g_height = FallHeight(box);
        if (static_cast<float>(g_height) < kLeastFallCm)
            return End(RV::Outcome::Invalid, "the host's box falls from %u cm, too little to tell", g_height);
        Say(kBoxAt, EidOf(box));
        return Go(2);
    }
    case 2: {
        const uint32_t cm = Heard(kFall);
        if (cm == kNone) return void(Late("slot 1's copy of the box"));
        Fact("the box falls from %u cm here and %u cm on slot 1", g_height, cm);
        if (cm + 100 < g_height || cm > g_height + 100)
            return End(RV::Outcome::Fail, "the host's box falls from %u cm and slot 1's from %u", g_height, cm);
        return Go(3);
    }
    case 3:
        if (!One(kTank) || !EidOf(One(kTank))) return void(Late("the Firetank out of the box"));
        return Go(4);
    case 4: {
        void* const tank = One(kTank);
        if (!tank) return End(RV::Outcome::Invalid, "the host's Firetank is gone");
        if (!FlameSeen(tank)) {
            OrderGuest(tank);
            return void(Late("the Firetank's own fire"));
        }
        g_refusedAt = coop::player_damage::RefusedIgnites();
        Say(kFlameAt, EidOf(tank));
        return Go(5);
    }
    case 5: {
        const uint32_t seen = Heard(kSeen);
        if (seen == kNone) return void(Late("slot 1's look at the flame"));
        return JudgeSeen(seen, /*last=*/false);
    }
    case 6:  // the flame reaches slot 1's body here, whose ignite is refused and sent
        if (coop::player_damage::RefusedIgnites() == g_refusedAt) {
            if (void* const tank = One(kTank)) OrderGuest(tank);
            return void(Late("the flame's reach of slot 1's body"));
        }
        Say(kBurnt);
        return Go(7);
    case 7: {
        const uint32_t lit = Heard(kLit);
        if (lit == kNone) return void(Late("slot 1's word of the fire"));
        if (!lit) return End(RV::Outcome::Fail, "the flame reached slot 1's body and slot 1 was not set alight");
        return End(RV::Outcome::Pass, "slot 1 saw the box fall from %u cm and its one Firetank, saw its flame, and was set "
                   "alight by it (%u time(s))", g_height, lit);
    }
    default:
        return;
    }
}

// ---- CLIENT (slot 1) ----
// The copy of the element the host named, or null while its class still loads.
void* CopyOf(uint32_t eid) {
    EL::WorldActor* const el = EL::WaMirrors().Get(static_cast<EL::ElementId>(eid));
    void* const actor = el && el->IsMirror() ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) ? actor : nullptr;
}

// The walk the host asks for, its place in three words with the z last. A newer place ends the walk in flight first;
// a walk that fails by itself is told to the host.
void Walk() {
    for (const uint32_t n = DM::Count(DM::Tag::kFiretank); g_walkRead < n; ++g_walkRead) {
        const uint32_t t = DM::TokenAt(DM::Tag::kFiretank, g_walkRead), word = t >> 24;
        const float cm = Cm(t & 0xFFFFFFu);
        if (word == kWalkX) g_walkTo.X = cm;
        if (word == kWalkY) g_walkTo.Y = cm;
        if (word == kWalkZ) {
            g_walkTo.Z = cm;
            g_walkWanted = true;
        }
    }
    if (g_walk) {
        const int state = g_walk->state.load();
        if (state == 0) {
            if (g_walkWanted) coop::director::CancelBackgroundWalk(*g_walk);
            return;
        }
        const bool failed = state == 2 && !g_walk->cancelled.load();
        g_walk.reset();
        if (failed) return Say(kNoWalk);
    }
    if (!g_walkWanted) return;
    g_walkWanted = false;
    Fact("walking to (%.0f, %.0f, %.0f)", g_walkTo.X, g_walkTo.Y, g_walkTo.Z);
    g_walk = coop::director::StartBackgroundWalk(g_walkTo, kWalkReachCm, kWalkDeadlineS);
}

void ClientTick() {
    static bool s_fall = false, s_seen = false, s_lit = false;
    if (g_step == 0) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(1);
    }
    Walk();
    const uint32_t box = Heard(kBoxAt), tank = Heard(kFlameAt);
    if (!s_fall && box != kNone && CopyOf(box)) {   // a copy that never comes is the host's INVALID
        s_fall = true;
        Say(kFall, FallHeight(CopyOf(box)));
    }
    if (!s_seen && tank != kNone && CopyOf(tank)) {
        s_seen = true;
        const bool on = FlameSeen(CopyOf(tank));
        Fact("%u Firetank(s) here, the copy's flame %s", Tanks(), on ? "on" : "off");
        Say(kSeen, (Tanks() << 1) | (on ? 1u : 0u));
    }
    if (!s_lit && Heard(kBurnt) != kNone) {
        s_lit = true;
        Fact("set alight %u time(s)", g_ignites);
        Say(kLit, g_ignites);
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || CurrentArm() == Arm::Off) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        g_host = session->role() == coop::net::Role::Host;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kFiretank);
        g_walkRead = g_markBase;
        Go(0);
        if (!sg::WatchName(kRowIgnite, kTagIgnite, &OnIgnite, nullptr))
            return End(RV::Outcome::Invalid, "the watch on ignite was refused");
    }
    if (g_ended) return;
    if (Heard(kEnded) != kNone) {
        Fact("the other peer said its verdict -- this one stops");
        if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
        g_ended = true;
        return;
    }
    if (!g_host) {
        if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
    } else if (CurrentArm() == Arm::Join) {
        HostJoin(*session);
    } else {
        HostLive(*session);
    }
}

}  // namespace coop::dev::firetank_drill
