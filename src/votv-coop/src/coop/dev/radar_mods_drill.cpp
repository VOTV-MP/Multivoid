// coop/dev/radar_mods_drill.cpp -- see coop/dev/radar_mods_drill.h.

#include "coop/dev/radar_mods_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/clear_hand.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/radar_mods_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/remote_prop.h"
#include "coop/player/remote_player.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace coop::dev::radar_mods_drill {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace RM = coop::radar_mods_sync;
namespace CR = ue_wrap::class_resolve;

constexpr const char* kTag = "radar-mods";
constexpr uint8_t kAsker = 1, kWitness = 2;
constexpr uint8_t kColours = 22;           // the radar colours module's EPhysicalModules byte
constexpr float kFarCm = 1500.f;           // the forged pull is sent from at least this far from the radar
constexpr float kStandCm = 150.f;          // the walk's stop before the radar
constexpr float kModuleStandCm = 70.f;     // the walk's stop by the dropped module: the hand's trace reaches about 2 m
constexpr int kWalkDeadlineS = 180;
constexpr uint64_t kBoundMs = 300000;      // every wait that ends on no event says INVALID past this (a join on a busy machine)

constexpr int kCarryTicks = 45;            // frames the held module is aimed at the slot before it is let go
// The hand holds its prop grabLen ahead of the camera, which the game's own wheel sets between these (mainPlayer_C's clamp);
// the carry walks to within kSlotStandCm of the slot when the camera stands outside them.
constexpr float kHoldMinCm = 50.f, kHoldMaxCm = 150.f, kHoldMarginCm = 10.f;
constexpr float kSlotStandCm = 80.f;    // flat: with the camera about a metre above the slot, about 130 cm from it

// The words (DevDrillMarker kRadarMods). Host to clients: what << 0, a module in bits 16..23 (the first slot's) and 24..31 (the
// second's, 0 for no check), or a slot index in bits 16..23 (kPlugged2). Clients to host: the sender's slot in bits 8..15.
constexpr uint32_t kPlugged = 1;     // host: its radar's slots hold these modules; judge your copy
constexpr uint32_t kGoPull = 2;      // host to the asker: the forged pull was refused, walk and pull
constexpr uint32_t kPulled = 3;      // host: it ran the asker's pull; judge your copy
constexpr uint32_t kGoPlug = 4;      // host to the asker: a module lies before the radar, grab it and let it go over a slot
constexpr uint32_t kPlugged2 = 5;    // host: the dropped module plugged its slot (bits 16..23); judge your copy
constexpr uint32_t kTookPlug = 0x10, kMissedPlug = 0x11, kForged = 0x12, kPressed = 0x13, kTookPull = 0x14, kMissedPull = 0x15;
constexpr uint32_t kDropped = 0x16, kTookPlug2 = 0x17, kMissedPlug2 = 0x18, kOwnPlug = 0x19;

bool Enabled() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::radar_mods_drill);
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[RADAR-DRILL] %s", buf);
}

bool g_ended = false;
void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    g_ended = true;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
}

uint32_t g_read = 0, g_base = 0;
bool NextWord(uint32_t& w) {
    if (DM::Count(DM::Tag::kRadarMods) - g_base <= g_read) return false;
    w = DM::TokenAt(DM::Tag::kRadarMods, g_base + g_read++);
    return true;
}

void* Radar() {
    for (void* r : R::FindObjectsByClass(L"panel_radar_C"))
        if (r && R::IsLive(r) && !R::NameStartsWith(R::NameOf(r), L"Default__")) return r;
    return nullptr;
}

uint8_t FirstSlot() {
    uint8_t s[4] = {};
    return RM::dev::ReadSlots(s) ? s[0] : 0xFF;
}

void* ColourClass() {
    const CR::Resolved cls = CR::ResolveClass(L"prop_physModule_radarColors_C", CR::AnyFamily(), CR::Load::Immediate);
    return cls.state == CR::ClassState::Found ? cls.cls : nullptr;
}

// The radar's slot mesh `name` (meshModule1..4).
void* SlotMesh(void* radar, const wchar_t* name) {
    const int32_t mo = radar ? R::FindPropertyOffset(R::ClassOf(radar), name) : -1;
    return mo >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(radar) + mo) : nullptr;
}

// HOST: a colour module spawned at the radar and put in the slot `mesh` names by the radar's own setUpgSlot, as a dropped module's
// overlap does.
bool Plug(void* radar, const wchar_t* meshName) {
    void* const mesh = SlotMesh(radar, meshName);
    ue_wrap::FVector at{};
    if (!mesh || !E::TryGetActorLocation(radar, at)) return false;
    void* const cls = ColourClass();
    void* const module = cls ? E::SpawnActor(cls, ue_wrap::FVector{at.X, at.Y, at.Z + 80.f}) : nullptr;
    ue_wrap::ParamFrame f(module ? R::FindDispatchFunctionCached(R::ClassOf(radar), L"setUpgSlot") : nullptr);
    return f.valid() && f.Set<void*>(L"upgrade", module) && f.Set<void*>(L"slotComponent", mesh) && ue_wrap::Call(radar, f);
}

// ---- the host ----

enum class H : uint8_t { WaitAsker, Plugged, Forged, Pull, Done, Drop, DropJudge };
H g_h = H::WaitAsker;
uint64_t g_hAt = 0;
bool g_askerTook = false, g_witnessTook = false, g_witnessTold = false, g_askerPulled = false, g_witnessPulled = false;
bool g_joinPlugged = false, g_askerDropTook = false, g_witnessDropTook = false;
uint32_t g_pulls0 = 0, g_reach0 = 0, g_other0 = 0, g_sent0 = 0;

uint32_t OtherRefusals() {
    uint32_t n = 0;
    for (uint8_t w = 0; w < static_cast<uint8_t>(RM::Why::kCount); ++w)
        if (static_cast<RM::Why>(w) != RM::Why::OutOfReach) n += RM::dev::Refused(static_cast<RM::Why>(w));
    return n;
}

void HGo(H h) {
    g_h = h;
    g_hAt = Now();
}

bool HLate(const char* why) {
    if (Now() - g_hAt <= kBoundMs) return false;
    Finish(RV::Outcome::Invalid, "%s", why);
    return true;
}

float AskerCm(N::Session&) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kAsker);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector a{}, b{};
    if (!body || !E::TryGetActorLocation(body, a) || !E::TryGetActorLocation(Radar(), b)) return -1.f;
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

void HostWord(N::Session& s, uint32_t w) {
    const uint8_t slot = static_cast<uint8_t>((w >> 8) & 0xFF);
    const uint32_t what = w & 0xFF;
    const char* const who = slot == kAsker ? "the asker" : "the witness";
    if (what == kMissedPlug) return Finish(RV::Outcome::Fail, "%s's copy did not take the host's plugged module", who);
    if (what == kMissedPull) return Finish(RV::Outcome::Fail, "%s's copy did not take the host's pull: its first slot still holds a module", who);
    if (what == kOwnPlug) return Finish(RV::Outcome::Fail, "%s's copy plugged the dropped module itself", who);
    if (what == kMissedPlug2) return Finish(RV::Outcome::Fail, "%s's copy did not show the module the host's copy plugged from the drop", who);
    if (what == kTookPlug2) (slot == kAsker ? g_askerDropTook : g_witnessDropTook) = true;
    if (what == kDropped && g_h == H::Drop) Fact("the asker let the module go over the radar");
    if (what == kTookPlug) {
        (slot == kAsker ? g_askerTook : g_witnessTook) = true;
        Fact("%s's copy took the host's plug (%s)", who, slot == kWitness ? "its join" : "live");
    }
    if (what == kTookPull) (slot == kAsker ? g_askerPulled : g_witnessPulled) = true;
    if (what == kForged && g_h == H::Plugged) {
        const float cm = AskerCm(s);
        if (cm >= 0.f && cm < kFarCm) return Finish(RV::Outcome::Invalid, "the asker stood %.0f cm from the radar at its forged pull", cm);
        Fact("the asker's forged pull came from %.0f cm away", cm);
        HGo(H::Forged);
    }
    if (what == kPressed && g_h == H::Pull) {
        // The press's ask rides the same ordered stream ahead of this word: it is queued, run or refused by now.
        if (RM::dev::PullsRun() == g_pulls0 && OtherRefusals() == g_other0 && RM::dev::Refused(RM::Why::OutOfReach) == g_reach0 &&
            !RM::dev::Queued(kAsker))
            return Finish(RV::Outcome::Fail, "the asker pressed its pull and no pull reached the host");
    }
}

void HostTick(N::Session& s) {
    uint32_t w = 0;
    while (!g_ended && NextWord(w)) HostWord(s, w);
    if (g_ended) return;
    // The join leg: a module plugged after the witness's save was cut and before its world is ready reaches it by its connect
    // replay alone, as a broadcast to a slot not yet ready is dropped.
    if (g_h != H::WaitAsker && !g_joinPlugged && !g_witnessTold && coop::join_window_baseline::HasCapture(kWitness) &&
        !s.IsSlotWorldReady(kWitness)) {
        g_joinPlugged = Plug(Radar(), L"meshModule2");
        if (!g_joinPlugged) return Finish(RV::Outcome::Invalid, "the host could not plug the join's module into its radar");
        Fact("the host plugged a module into its second slot inside the witness's join window");
    }
    // A joiner: once its world is ready, its copy (the connect replay's state) is judged against the host's plugs.
    if (g_h != H::WaitAsker && !g_witnessTold && s.IsSlotWorldReady(kWitness)) {
        g_witnessTold = true;
        if (!g_joinPlugged) return Finish(RV::Outcome::Invalid, "the witness's join window held no plug (its save was cut before the first)");
        DM::SendToSlot(s, kWitness, DM::Tag::kRadarMods, kPlugged | (kColours << 16) | (kColours << 24));
    }
    switch (g_h) {
    case H::WaitAsker: {
        if (!s.IsSlotWorldReady(kAsker)) return void(HLate("the asker never became world ready"));
        void* const radar = Radar();
        if (!radar || !Plug(radar, L"meshModule1")) return Finish(RV::Outcome::Invalid, "the host could not plug a colour module into its radar");
        if (FirstSlot() != kColours) return Finish(RV::Outcome::Invalid, "the host's radar's first slot reads %u after the plug", FirstSlot());
        Fact("the host plugged the colour module into its radar's first slot");
        DM::Send(s, DM::Tag::kRadarMods, kPlugged | (kColours << 16));
        g_pulls0 = RM::dev::PullsRun();
        g_reach0 = RM::dev::Refused(RM::Why::OutOfReach);
        g_other0 = OtherRefusals();
        HGo(H::Plugged);
        return;
    }
    case H::Plugged:
        HLate("the asker never forged its pull");
        return;
    case H::Forged:
        if (RM::dev::PullsRun() != g_pulls0) return Finish(RV::Outcome::Fail, "the host ran the asker's forged pull from out of reach");
        if (OtherRefusals() != g_other0) return Finish(RV::Outcome::Invalid, "the forged pull was refused for another reason than its reach");
        if (RM::dev::Refused(RM::Why::OutOfReach) == g_reach0) return void(HLate("the forged pull was never judged"));
        // The witness joins after the asker: the pull waits for its copy's word on the plug, which its join brought.
        if (!g_witnessTook) return void(HLate("the witness never judged its copy of the plug"));
        Fact("the forged pull was refused: out of reach");
        g_reach0 = RM::dev::Refused(RM::Why::OutOfReach);
        DM::SendToSlot(s, kAsker, DM::Tag::kRadarMods, kGoPull);
        HGo(H::Pull);
        return;
    case H::Pull:
        if (RM::dev::PullsRun() == g_pulls0) return void(HLate("the asker's pull never ran on the host"));
        if (FirstSlot() != 0) return Finish(RV::Outcome::Fail, "the host ran the asker's pull and its radar's first slot reads %u", FirstSlot());
        Fact("the host ran the asker's pull: its first slot is empty");
        DM::Send(s, DM::Tag::kRadarMods, kPulled);
        HGo(H::Done);
        return;
    case H::Done: {
        if (!g_askerPulled || !g_witnessPulled) return void(HLate("a client never judged its copy"));
        // The drop leg: the module the pull dropped before the radar, which the asker carries over a slot. A second
        // module spawned beside it took the asker's trace, and its hand grabbed the other one.
        g_sent0 = RM::dev::StatesSent();
        Fact("the host's pull dropped its colour module before its radar");
        DM::SendToSlot(s, kAsker, DM::Tag::kRadarMods, kGoPlug);
        HGo(H::Drop);
        return;
    }
    case H::Drop: {
        // The host's updModules POST tells the clients its slots: the plug of the dropped module is one such tell.
        if (RM::dev::StatesSent() == g_sent0) return void(HLate("the dropped module never plugged into the host's radar"));
        uint8_t slots[4] = {};
        if (!RM::dev::ReadSlots(slots)) return Finish(RV::Outcome::Invalid, "the host's radar's slots do not read");
        int index = -1;
        for (int i = 0; i < 4 && index < 0; ++i)
            if (i != 1 && slots[i] == kColours) index = i;   // the second slot holds the join's module
        if (index < 0) {
            g_sent0 = RM::dev::StatesSent();   // a tell of another change: wait for the next
            return;
        }
        Fact("the host's copy plugged the dropped module into its slot %d", index);
        DM::Send(s, DM::Tag::kRadarMods, kPlugged2 | (static_cast<uint32_t>(index) << 16));
        HGo(H::DropJudge);
        return;
    }
    case H::DropJudge:
        if (!g_askerDropTook || !g_witnessDropTook) return void(HLate("a client never judged its copy of the dropped module"));
        Finish(RV::Outcome::Pass, "the host's plug reached the asker live and the witness at its join, the forged pull from afar was "
                                  "refused, the asker's pull ran on the host and every copy emptied its slot, and the module the "
                                  "asker let go over the radar was plugged by the host's copy alone and shown on both copies");
        return;
    }
}

// ---- the clients ----

enum class C : uint8_t { WaitPlug, Forge, WaitGo, Walk, WaitPull, WaitDrop, WaitRest, WalkModule, Grab, CarryWalk, Carry, Drop, Done };
C g_c = C::WaitPlug;
uint64_t g_cAt = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
std::unique_ptr<coop::director::AimedGrab> g_grab;
coop::director::ClearHand g_clear;
int g_carry = 0;
int g_grabTries = 0;
void* g_held = nullptr;   // the module the hand took
bool g_ownSaid = false;   // this copy's own plug of the dropped module was said

// CLIENT: the colour module nearest the radar, the host's drop's copy here.
void* DroppedModule(void* radar) {
    ue_wrap::FVector r{};
    if (!radar || !E::TryGetActorLocation(radar, r)) return nullptr;
    void* best = nullptr;
    float bestD = 300.f * 300.f;   // within 3 m of the radar
    for (void* m : R::FindObjectsByClass(L"prop_physModule_radarColors_C")) {
        ue_wrap::FVector a{};
        if (!m || !R::IsLive(m) || R::NameStartsWith(R::NameOf(m), L"Default__") || !E::TryGetActorLocation(m, a)) continue;
        const float d = (a.X - r.X) * (a.X - r.X) + (a.Y - r.Y) * (a.Y - r.Y) + (a.Z - r.Z) * (a.Z - r.Z);
        if (d < bestD) {
            bestD = d;
            best = m;
        }
    }
    return best;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

// The radar's third slot's place, the target of the carry: its mesh's BeginOverlap is the game's own plug (setUpgSlot).
bool SlotPlace(ue_wrap::FVector& at) {
    void* const mesh = SlotMesh(Radar(), L"meshModule3");
    return mesh && ue_wrap::engine::TryGetComponentLocation(mesh, at);
}

// The hand's hold distance set as the game's wheel sets it: the held prop's target is the camera plus the view times grabLen.
bool SetHoldLength(void* me, float cm) {
    const int32_t off = me ? ue_wrap::reflected_offset::MainPlayer_grabLen() : -1;
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<char*>(me) + off) = cm;
    return true;
}

void Say(N::Session& s, uint32_t what) {
    DM::Send(s, DM::Tag::kRadarMods, what | (static_cast<uint32_t>(coop::players::Registry::Get().LocalPeerId()) << 8));
}

// The asker's pull, as the game's own press on a looked-at slot: lookAtSlot and lookAtModule set as its trace sets them, action 4.
bool Press(void* radar, void* me) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(radar), L"lookAtSlot", off, mask) || off < 0) return false;
    static_cast<uint8_t*>(radar)[off] |= mask;
    const int32_t mo = R::FindPropertyOffset(R::ClassOf(radar), L"lookAtModule");
    if (mo < 0) return false;
    static_cast<uint8_t*>(radar)[mo] = FirstSlot();
    ue_wrap::FVector at{};
    E::TryGetActorLocation(radar, at);
    return ue_wrap::prop_use::CallActionOptionIndex(radar, me, nullptr, at, 4, nullptr);
}

void ClientTick(N::Session& s) {
    const bool asker = coop::players::Registry::Get().LocalPeerId() == kAsker;
    uint32_t w = 0;
    while (NextWord(w)) {
        const uint32_t what = w & 0xFF;
        if (what == kPlugged && g_c == C::WaitPlug) {
            const uint8_t want = static_cast<uint8_t>((w >> 16) & 0xFF), want2 = static_cast<uint8_t>((w >> 24) & 0xFF);
            uint8_t slots[4] = {0xFF, 0xFF, 0xFF, 0xFF};
            RM::dev::ReadSlots(slots);
            const bool took = slots[0] == want && (want2 == 0 || slots[1] == want2);
            Fact("the host's plug: this copy's slots read %u,%u (want %u,%u)", slots[0], slots[1], want, want2);
            Say(s, took ? kTookPlug : kMissedPlug);
            g_c = took ? (asker ? C::Forge : C::WaitPull) : C::Done;
            g_cAt = Now();
        } else if (what == kGoPull && g_c == C::WaitGo) {
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(Radar(), at)) return Finish(RV::Outcome::Invalid, "the radar's place does not read here");
            g_walk = coop::director::StartBackgroundWalk(at, kStandCm, kWalkDeadlineS);
            if (!g_walk) return Finish(RV::Outcome::Invalid, "the walk to the radar did not start");
            g_c = C::Walk;
        } else if (what == kPulled && g_c == C::WaitPull) {
            const bool took = FirstSlot() == 0;
            Fact("the host's pull: this copy's first slot reads %u", FirstSlot());
            Say(s, took ? kTookPull : kMissedPull);
            g_c = took ? C::WaitDrop : C::Done;
        } else if (what == kGoPlug && g_c == C::WaitDrop && asker) {
            g_c = C::WaitRest;
        } else if (what == kPlugged2 && (g_c == C::WaitDrop || g_c == C::Done)) {
            const uint32_t index = (w >> 16) & 0xFF;
            uint8_t slots[4] = {};
            const bool read = RM::dev::ReadSlots(slots) && index < 4;
            Fact("the host's copy plugged the dropped module into slot %u: this copy reads %u (own plugs %u)", index,
                 read ? slots[index] : 0xFF, RM::dev::PlugsRun());
            Say(s, RM::dev::PlugsRun() != 0 ? kOwnPlug : read && slots[index] == kColours ? kTookPlug2 : kMissedPlug2);
            g_c = C::Done;
        }
    }
    // A copy that plugged a module itself (the plug red) says so at once, whatever leg it is in.
    if (!g_ownSaid && RM::dev::PlugsRun() != 0) {
        g_ownSaid = true;
        Say(s, kOwnPlug);
    }
    switch (g_c) {
    case C::Forge: {
        // A pull of the plugged module sent as the gate sends one, from wherever this player stands before its walk.
        N::PhysModsStatePayload p{};
        p.op = RM::kOpRadarPull;
        p.byte = kColours;
        s.SendReliableToSlot(0, N::ReliableKind::PhysModsState, &p, sizeof(p));
        Say(s, kForged);
        g_c = C::WaitGo;
        return;
    }
    case C::Walk: {
        const int st = g_walk ? g_walk->state.load() : 2;   // 0 running, 1 arrived, 2 failed
        if (st == 0) return;
        void* const me = coop::players::Registry::Get().Local();
        if (st != 1 || !me) return Finish(RV::Outcome::Invalid, "the walk to the radar did not arrive");
        const uint32_t asked0 = RM::dev::PullsAsked();
        if (!Press(Radar(), me)) return Finish(RV::Outcome::Invalid, "the asker's press on the radar could not be made");
        Fact("the asker pressed its pull (asked %u)", RM::dev::PullsAsked() - asked0);
        Say(s, kPressed);
        g_c = C::WaitPull;
        return;
    }
    case C::WaitRest: {
        // The dropped copy falls under the host's drive, parked here with its physics off, where the hand cannot take it:
        // the walk starts once the drive's End has handed the copy its physics back.
        void* const module = DroppedModule(Radar());
        ue_wrap::FVector at{};
        if (!module || !E::TryGetActorLocation(module, at))
            return Finish(RV::Outcome::Invalid, "the host's dropped module has no copy near the radar here");
        if (coop::prop_drive_stream::IsParked(module) || coop::remote_prop::IsActorUnderAnyDrive(module)) return;
        // The module lies beyond the asker's 1.5 m stop before the radar, out of the hand's reach: walk to it first.
        g_walk = coop::director::StartBackgroundWalk(at, kModuleStandCm, kWalkDeadlineS);
        if (!g_walk) return Finish(RV::Outcome::Invalid, "the walk to the dropped module did not start");
        g_c = C::WalkModule;
        return;
    }
    case C::WalkModule: {
        const int st = g_walk ? g_walk->state.load() : 2;   // 0 running, 1 arrived, 2 failed
        if (st == 0) return;
        void* const me = coop::players::Registry::Get().Local();
        void* const module = DroppedModule(Radar());
        if (st != 1 || !me || !module) return Finish(RV::Outcome::Invalid, "the walk to the dropped module did not arrive");
        g_grab = std::make_unique<coop::director::AimedGrab>(me, module);
        g_c = C::Grab;
        return;
    }
    case C::Grab: {
        const coop::director::GrabState st = g_grab ? g_grab->Tick() : coop::director::GrabState::Failed;
        if (st == coop::director::GrabState::Working) return;
        if (st == coop::director::GrabState::Failed) {
            void* const me = coop::players::Registry::Get().Local();
            void* const module = DroppedModule(Radar());
            Fact("the asker's grab try %d of the dropped module failed: %s", g_grabTries + 1, g_grab ? g_grab->Why() : "none");
            if (++g_grabTries >= 2 || !me || !module)
                return Finish(RV::Outcome::Invalid, "the asker's grab of the dropped module failed: %s", g_grab ? g_grab->Why() : "none");
            g_grab = std::make_unique<coop::director::AimedGrab>(me, module);
            return;
        }
        g_held = DroppedModule(Radar());
        g_carry = 0;
        ue_wrap::FVector slot{};
        if (!SlotPlace(slot)) return Finish(RV::Outcome::Invalid, "the radar's third slot does not read");
        const float d = Dist(E::GetCameraLocation(), slot);
        if (d >= kHoldMinCm + kHoldMarginCm && d <= kHoldMaxCm - kHoldMarginCm) {
            g_c = C::Carry;
            return;
        }
        Fact("the camera stands %.0f cm from the third slot: the asker carries the module to within %.0f cm of it", d, kSlotStandCm);
        g_walk = coop::director::StartBackgroundWalk(slot, kSlotStandCm, kWalkDeadlineS, true);
        if (!g_walk) return Finish(RV::Outcome::Invalid, "the carry to the third slot did not start");
        g_c = C::CarryWalk;
        return;
    }
    case C::CarryWalk: {
        const int st = g_walk ? g_walk->state.load() : 2;   // 0 running, 1 arrived, 2 failed
        if (st == 0) return;
        if (st != 1) return Finish(RV::Outcome::Invalid, "the carry to the third slot did not arrive");
        g_c = C::Carry;
        return;
    }
    case C::Carry: {
        // The held module follows the view at the hold distance: the view is turned to the third slot and the hold set to
        // the camera's distance from it, so the module sits in the slot's overlap; then the hand lets it go.
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        void* const ctrl = me ? E::GetController(me) : nullptr;
        if (!ctrl || !SlotPlace(at)) return Finish(RV::Outcome::Invalid, "the radar's third slot or this player's controller does not read");
        if (!g_held || !R::IsLive(g_held)) {
            // The host's copy took the module into the slot while the hand held it, and its plug ended this copy.
            Fact("the held module was plugged by the host's copy before the hand let it go");
            Say(s, RM::dev::PlugsRun() != 0 ? kOwnPlug : kDropped);
            g_c = C::WaitDrop;
            return;
        }
        const ue_wrap::FVector cam = E::GetCameraLocation();
        const float d = Dist(cam, at);
        if (d < kHoldMinCm || d > kHoldMaxCm)
            return Finish(RV::Outcome::Invalid, "the asker's camera stands %.0f cm from the third slot, outside the hand's %.0f..%.0f cm", d,
                          kHoldMinCm, kHoldMaxCm);
        if (!SetHoldLength(me, d)) return Finish(RV::Outcome::Invalid, "this player's grabLen does not read");
        E::SetControlRotation(ctrl, coop::director::LookAt(cam, at));
        if (++g_carry < kCarryTicks) return;
        ue_wrap::FVector m{};
        E::TryGetActorLocation(g_held, m);
        Fact("the held module stands %.0f cm from the third slot (the camera %.0f cm) before the hand lets it go", Dist(m, at), d);
        g_c = C::Drop;
        return;
    }
    case C::Drop: {
        const coop::director::ClearState st = g_clear.Tick();
        if (st == coop::director::ClearState::Working) return;
        if (st == coop::director::ClearState::Failed) return Finish(RV::Outcome::Invalid, "the asker's hand did not let the module go: %s", g_clear.Why());
        Fact("the asker let the module go over the radar's third slot (own plugs %u, cancelled %u)", RM::dev::PlugsRun(),
             RM::dev::PlugsCancelled());
        Say(s, RM::dev::PlugsRun() != 0 ? kOwnPlug : kDropped);
        g_c = C::WaitDrop;
        return;
    }
    default: return;
    }
}

bool g_started = false;

}  // namespace

void Tick(N::Session* session) {
    if (!Enabled() || !session || !session->connected() || g_ended) return;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_base = DM::Count(DM::Tag::kRadarMods);
        g_read = 0;
        g_hAt = g_cAt = Now();
    }
    if (session->role() == N::Role::Host) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!Enabled()) return;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_grab.reset();
    g_held = nullptr;
    g_ownSaid = false;
    g_started = false;
    g_c = C::WaitPlug;
}

}  // namespace coop::dev::radar_mods_drill
