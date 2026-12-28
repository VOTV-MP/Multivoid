// coop/dev/hole_drill.cpp -- see coop/dev/hole_drill.h.
//
// A FAIL is decided on what a peer counted, or on a look slot 1 took for kLookMs. A bound only says INVALID.

#include "coop/dev/hole_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_mirror_brain.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/hole_sync.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::hole_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EF = coop::event_fire_sync;
namespace HS = coop::hole_sync;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kTag = "hole";
enum class Arm : uint8_t { Off, Open, Join, Hunt };

// Host to slot 1: kParts with the host's parts (Parts), kWalk once the Igetis's montage is over, kStruck once a hit was sent.
// Slot 1 to the host: kSame with the parts it has, kNot with what is wrong (kWhat), kWalked, kHurt.
constexpr uint32_t kEnded = 1, kParts = 2, kWalk = 3, kStruck = 4, kSame = 5, kNot = 6, kWalked = 7, kHurt = 8;
constexpr const char* kWhat[] = {"its parts are not the host's", "its guards ran a brain of their own",
                                 "its Igetis did not go to the device", "its Igetis threw a capsule of its own",
                                 "no shot was fired there", "no guard of its aimed at it",
                                 "a copy's own shot hurt it", "it took no hit"};
constexpr uint64_t kBoundMs = 240000;
constexpr uint64_t kLookMs = 20000;
constexpr uint64_t kSteadyMs = 6000;
constexpr uint64_t kRefireMs = 8000;
constexpr uint32_t kEnough = 100;   // so many chances and not one taken is a FAIL
constexpr uint32_t kHits = 4;       // a stray shot can cross a body: so many are aim
constexpr uint32_t kShots = 800;

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_again = false, g_walked = false;
int g_step = 0;
uint32_t g_markBase = 0, g_partsHeard = 0, g_parts = 0, g_hitsBefore = 0;
uint64_t g_stepAt = 0, g_steadyAt = 0;
FVector g_box{};

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::hole_drill);
        return v == "open" ? Arm::Open : v == "join" ? Arm::Join : v == "hunt" ? Arm::Hunt : Arm::Off;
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
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kHole, token);
    else DM::Send(*g_session, DM::Tag::kHole, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kHole) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kHole, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

int Live(const wchar_t* cls, void** out, int cap) {
    const int n = (std::min)(static_cast<int>(ue_wrap::world_instances::Find(cls, out, cap)), cap);
    return static_cast<int>(std::remove_if(out, out + n, [](void* o) { return !o || !R::IsLive(o); }) - out);
}
void* First(const wchar_t* cls) {
    void* one[4];
    return Live(cls, one, 4) > 0 ? one[0] : nullptr;
}
uint32_t CountOf(const wchar_t* cls) {
    void* all[128];
    return static_cast<uint32_t>(Live(cls, all, 128));
}

// The rooms, the devices, the guards and the Igetis that stand here, in one number.
uint32_t Parts() {
    return CountOf(L"holeBottom_C") << 20 | CountOf(L"holeDevice_C") << 16 | CountOf(L"kavotia_C") << 4 | CountOf(L"igetis_C");
}
std::string Told(uint32_t p) {
    return std::to_string(p >> 20) + " room(s), " + std::to_string((p >> 16) & 15u) + " device(s), " +
           std::to_string((p >> 4) & 0xFFFu) + " guard(s), " + std::to_string(p & 15u) + " Igetis";
}

void* Field(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

bool Walking() { return ue_wrap::anim::IsAnyMontagePlaying(Field(First(L"igetis_C"), L"igetis1_animHole7")); }

bool PlaceOf(const wchar_t* cls, FVector& at) {
    void* const a = First(cls);
    return a && E::TryGetActorLocation(a, at);
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// While the step waits: INVALID past the bound.
void Wait(const char* what) {
    if (Past(kBoundMs)) End(RV::Outcome::Invalid, "%s", what);
}

// Tells slot 1 the host's parts as they stand; the step after hears its answer.
void AskParts() {
    g_parts = Parts();
    UE_LOGI("[HOLE-DRILL] [H] the host has %s", Told(g_parts).c_str());
    Say(kParts, g_parts);
}

// The hunt: what the guards made of slot 1.
void HuntTick() {
    const HS::Counts& n = HS::Seen();
    if (g_step == 20) {
        if (n.inRange >= kEnough && n.handed == 0)
            return End(RV::Outcome::Fail, "a guard had slot 1 in range %u times and was never handed it", n.inRange);
        if (n.shots >= kShots && n.delivered < kHits)
            return End(RV::Outcome::Fail, "%u of the guards' %u shots crossed slot 1's body: they do not aim at it", n.delivered, n.shots);
        if (n.delivered < kHits) return Wait("too few shots crossed slot 1's body");
        Say(kStruck, n.delivered);
        return Go(21);
    }
    if (Heard(kHurt).empty()) return Wait("slot 1 said nothing of its hit");
    End(RV::Outcome::Pass, "a guard was handed slot 1 (%u), %u of the guards' %u shots struck it, and slot 1 saw and took them",
        n.handed, n.delivered, n.shots);
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (const auto wrong = Heard(kNot); !wrong.empty())
        return End(RV::Outcome::Fail, "slot 1: %s (the host's step %d)", kWhat[(std::min)(wrong[0], 7u)], g_step);
    const uint32_t held = HS::Seen().held;
    FVector at{};
    switch (g_step) {
    case 0:   // fired again if the session's first frames dropped it
        if (!coop::host_world_settle::Settled() || (CurrentArm() != Arm::Join && !GuestIn(s))) return;
        if (Parts() != 0) return End(RV::Outcome::Invalid, "the host's world already has %s", Told(Parts()).c_str());
        EF::HostFire(EF::FireKind::RunEvent, L"rozitalHole", L"None");
        return Go(1);
    case 1:
        if (void* const ctl = First(L"event_bottomHoleController_C")) {
            if (!E::TryGetComponentLocation(Field(ctl, L"Box"), g_box) || !E::SetActorLocation(me, g_box))
                return End(RV::Outcome::Invalid, "the host could not step into the controller's box");
            return Go(2);
        }
        if (!Past(kRefireMs)) return;
        if (g_again) return End(RV::Outcome::Invalid, "the event made no controller");
        g_again = true;
        return Go(0);
    case 2: {   // the patrol bears its guards over some seconds, and the Igetis last
        const uint32_t now = Parts();
        if (now != g_parts || !First(L"igetis_C") || !First(L"holeDevice_C")) {
            g_parts = now;
            g_steadyAt = ::GetTickCount64();
            return Wait("the Hole did not open");
        }
        if (::GetTickCount64() - g_steadyAt < kSteadyMs) return;
        if (CurrentArm() == Arm::Join && s.IsSlotWorldReady(1))
            return End(RV::Outcome::Invalid, "slot 1 was in before the Hole was open");
        return Go(3);
    }
    case 3:
        if (!GuestIn(s)) return Wait("slot 1 did not come in");
        if (Parts() != g_parts)
            return End(RV::Outcome::Fail, "the host's Hole had %s, and has %s once slot 1 is in", Told(g_parts).c_str(), Told(Parts()).c_str());
        AskParts();
        return Go(4);
    case 4:
        if (Heard(kSame).empty()) return Wait("slot 1 said nothing of its parts");
        if (CurrentArm() == Arm::Join && Parts() != g_parts)
            return End(RV::Outcome::Fail, "the host's Hole had %s, and lost some to slot 1's join", Told(g_parts).c_str());
        if (CurrentArm() == Arm::Join)
            return End(RV::Outcome::Pass, "slot 1 joined into the open Hole and has its %s", Told(g_parts).c_str());
        if (CurrentArm() == Arm::Hunt) {
            if (!PlaceOf(L"holeDevice_C", at) || !coop::teleport_client::OrderToPose(s, 1, {at.X + 7000.f, at.Y, at.Z + 300.f}, {}))
                return End(RV::Outcome::Invalid, "slot 1 could not be sent to the Hole");
            return Go(20);
        }
        if (!PlaceOf(L"igetis_C", at) || !E::SetActorLocation(me, {at.X + 300.f, at.Y, at.Z + 100.f}))
            return End(RV::Outcome::Invalid, "the host could not go to the Igetis");
        return Go(5);
    case 5:
        if (!Walking()) return Wait("the host's Igetis did not go to the device");
        return Go(6);
    case 6:
        if (Walking()) return Wait("the host's Igetis did not come to rest");
        Say(kWalk);
        return Go(7);
    case 7:   // slot 1 goes to the Igetis, then the host leaves it there
        if (Heard(kWalked).empty()) return Wait("slot 1 said nothing of its Igetis");
        if (!PlaceOf(L"igetis_C", at) || !coop::teleport_client::OrderToPose(s, 1, {at.X + 300.f, at.Y, at.Z + 100.f}, {}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent to the Igetis");
        return Go(8);
    case 8:
        if (!Past(4000)) return;
        if (!E::SetActorLocation(me, g_box)) return End(RV::Outcome::Invalid, "the host could not leave the Igetis");
        return Go(9);
    case 9:
        if (!First(L"igetis_C"))
            return End(held ? RV::Outcome::Fail : RV::Outcome::Invalid, "the event ended in front of slot 1 (its end was asked %u time(s))", held);
        if (held < 3) return Wait("the game did not ask for the event's end");
        if (!coop::teleport_client::OrderToPose(s, 1, {g_box.X, g_box.Y, g_box.Z + 50.f}, {}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent back");
        return Go(10);
    case 10:
        if (First(L"igetis_C")) return Wait("the event did not end once slot 1 had left");
        if (!Past(3000)) return;
        AskParts();
        return Go(11);
    case 11:
        if (Heard(kSame).size() < 2) return Wait("slot 1 said nothing of its parts at the end");
        return End(RV::Outcome::Pass, "slot 1 had the host's parts, its Igetis went to the device, the event stayed for it (%u) and ended after it, leaving %s",
                   held, Told(g_parts).c_str());
    default:
        return HuntTick();
    }
}

void Wrong(uint32_t what) {
    const HS::Counts& n = HS::Seen();
    UE_LOGW("[HOLE-DRILL] [C] %s: %s here; copies %u, plays %u, refused hits %u, brain refusals %u, throws refused %llu", kWhat[what],
            Told(Parts()).c_str(), n.copies, n.plays, n.copyHits, coop::npc_mirror_brain::RefusedRuns(L"kavotia_C"),
            static_cast<unsigned long long>(coop::spawn_authority::RefusalCount("igetis.throw")));
    Say(kNot, what);
    Go(99);
}

bool AimedAt(void* me) {
    void* guards[128];
    const int n = Live(L"kavotia_C", guards, 128);
    return std::any_of(guards, guards + n, [me](void* g) { return Field(g, L"lookingAt") == me; });
}

void ClientTick() {
    if (g_step == 99 || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    const HS::Counts& n = HS::Seen();
    if (n.copyHurts) return Wrong(6);
    switch (g_step) {
    case 0: {   // the host's next word
        const auto parts = Heard(kParts);
        if (parts.size() > g_partsHeard) {
            g_parts = parts[g_partsHeard++];
            g_hitsBefore = coop::player_hit::AppliedCount();
            return Go(1);
        }
        if (!g_walked && !Heard(kWalk).empty()) return Go(2);
        if (!Heard(kStruck).empty()) return Go(3);
        return;
    }
    case 1:   // its parts are the host's, now or within the look, and no twin comes after
        if (Parts() != g_parts) {
            if (Past(kLookMs)) Wrong(0);
            return;
        }
        if (!Past(3000)) return;
        if ((g_parts & 0xFFF0u) && coop::npc_mirror_brain::RefusedRuns(L"kavotia_C") == 0) return Wrong(1);
        UE_LOGI("[HOLE-DRILL] [C] slot 1 has %s", Told(Parts()).c_str());
        Say(kSame, Parts());
        return Go(0);
    case 2:   // the host's Igetis is back at rest; its copy may end a moment later
        if (n.plays == 0) return Wrong(2);
        if (Walking() && !Past(kLookMs)) return;
        if (coop::spawn_authority::RefusalCount("igetis.throw") == 0) return Wrong(3);
        g_walked = true;
        Say(kWalked);
        return Go(0);
    case 3:
        if (coop::player_hit::AppliedCount() == g_hitsBefore) {
            if (Past(kLookMs)) Wrong(7);
            return;
        }
        if (n.copies == 0) return Wrong(4);
        if (!AimedAt(me)) {
            if (Past(kLookMs)) Wrong(5);
            return;
        }
        UE_LOGI("[HOLE-DRILL] [C] slot 1 took a hit, %u shot(s) fired here, %u of their own hits refused", n.copies, n.copyHits);
        Say(kHurt);
        return Go(99);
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
        g_markBase = DM::Count(DM::Tag::kHole);
        Go(0);
    }
    if (!Heard(kEnded).empty()) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::hole_drill
