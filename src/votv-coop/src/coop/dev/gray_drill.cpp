// coop/dev/gray_drill.cpp -- see coop/dev/gray_drill.h.
//
// Every step waits on an event: the game's own write on the host, or a marker the other peer sent behind the lane's own
// message (one ordered stream). A bound only says INVALID; a FAIL is said where it is known.

#include "coop/dev/gray_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"

#include "ue_wrap/actors/creature_body.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::gray_drill {
namespace {

namespace A  = ue_wrap::atv;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace EF = coop::event_fire_sync;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTouch, "gray_drill", L"grayTest_C",
           L"BndEvt__grayTest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowPunch, "gray_drill", L"mainPlayer_C", L"punch", Declared);
constexpr int kTagTouch = 0x47444854;  // 'GDHT'
constexpr int kTagPunch = 0x47444850;  // 'GDHP'

constexpr const char* kTag = "grays";
constexpr const wchar_t* kController = L"grayEventController_C";
enum class Arm : uint8_t { Off, Live, Join };

// The words (tag kGrays). Host to slot 1: kLock (its ATV is locked; the state is ahead on the stream), kTouch (a Gray took
// slot 1's body), kFree (the event is over). Slot 1 answers each with one of the pair after it. Either: kEnded.
constexpr uint32_t kEnded = 1, kLock = 2, kTouch = 3, kFree = 4, kLockNo = 5, kLockYes = 6, kHitNo = 7, kHitYes = 8,
                   kFreeNo = 9, kFreeYes = 10;
constexpr uint64_t kBoundMs = 150000;   // past the minute the controller stands after a touch

constexpr float kClearCm = 20000.f;     // out of a Gray's reach

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false, g_host = false;
uint32_t g_markBase = 0;
int g_step = 0;
uint64_t g_stepAt = 0, g_putAt = 0;
unsigned g_punches = 0;    // punches of this machine's own player
bool g_touched = false;    // HOST: slot 1's body took a Gray

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::gray_drill);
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
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[GRAY-DRILL] [%c] %s", g_host ? 'H' : 'C', buf);
}

void Say(uint32_t word) {
    if (g_host) DM::SendToSlot(*g_session, 1, DM::Tag::kGrays, word);
    else DM::Send(*g_session, DM::Tag::kGrays, word);
}

void End(RV::Outcome o, const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
    if (g_session) Say(kEnded);
    g_ended = true;
}

bool Late(const char* what) {
    if (Now() - g_stepAt <= kBoundMs) return false;
    End(RV::Outcome::Invalid, "%s did not come within %llu s", what, static_cast<unsigned long long>(kBoundMs / 1000));
    return true;
}

uint32_t PeerWord(uint32_t lo, uint32_t hi) {
    const uint32_t n = DM::Count(DM::Tag::kGrays) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t w = DM::TokenAt(DM::Tag::kGrays, g_markBase + k);
        if (w >= lo && w <= hi) return w;
    }
    return 0;
}

void* One(const wchar_t* cls) {
    void* one[1] = {};
    return ue_wrap::world_instances::Find(cls, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

// The story ATV's lock: 1 locked, 0 free, -1 with no ATV to read.
int Locked() {
    void* const atv = A::EnsureResolved() ? A::StoryAtv() : nullptr;
    return atv ? (A::GetZapped(atv) ? 1 : 0) : -1;
}

sg::Verdict OnPunch(const sg::Call& c) {
    if (coop::players::Registry::Get().IsLocal(c.object)) ++g_punches;
    return sg::Verdict::Run;
}

void OnTouchPost(const sg::Call& c) {
    static R::ParamOffset sOther{L"OtherActor"};
    const int32_t off = sOther.Of(c.function);
    void* other = nullptr;
    if (off >= 0 && c.locals) std::memcpy(&other, c.locals + off, sizeof(other));
    auto& reg = coop::players::Registry::Get();
    if (!other || (!reg.IsLocal(other) && !reg.IsPuppet(other))) return;
    ue_wrap::FVector a{}, b{};
    E::TryGetActorLocation(c.object, a);
    E::TryGetActorLocation(other, b);
    void* const sphere = ue_wrap::creature_body::ComponentOf(c.object, L"Sphere");
    const int32_t rad = sphere ? R::FindPropertyOffset(R::ClassOf(sphere), L"SphereRadius") : -1;
    float radius = -1.f;
    if (rad >= 0) std::memcpy(&radius, static_cast<const uint8_t*>(sphere) + rad, sizeof(radius));
    Fact("slot %u's body took a Gray %.0f, %.0f, %.0f cm away (its sphere's radius is %.0f); own punches so far %u",
         static_cast<unsigned>(reg.PeerIdOfActor(other)), b.X - a.X, b.Y - a.Y, b.Z - a.Z, radius, g_punches);
    if (reg.IsPuppet(other) && reg.PeerIdOfActor(other) == 1) g_touched = true;
}

// ---- HOST ----
bool Fire() {
    if (Locked() != 0) {
        End(RV::Outcome::Invalid, "the host has no free story ATV to lock");
        return false;
    }
    if (EF::HostFire(EF::FireKind::RunEvent, L"graysforest", L"None")) return true;
    End(RV::Outcome::Invalid, "the fire of graysforest was refused");
    return false;
}

bool SpawnGrays() {
    void* const c = One(kController);
    ue_wrap::ParamFrame f(c ? R::FindDispatchFunctionCached(R::ClassOf(c), L"Spawn") : nullptr);
    return f.valid() && ue_wrap::Call(c, f);   // its Grays are listed a little later: step 4 waits for one
}

// A Gray onto slot 1's body, again each second until the game says the body took it. Both players stand at the one spawn, so
// the host's is lifted out of the Gray's reach (its sphere is 50 m) for the move, and put back, the Gray gone first, before the frame ends.
void PutGrayOnGuest() {
    if (Now() - g_putAt < 1000) return;
    g_putAt = Now();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
    void* const gray = One(ue_wrap::profile::name::NpcClass_GrayTest);
    ue_wrap::FVector at{};
    void* const mine = coop::players::Registry::Get().Local();
    ue_wrap::FVector home{};
    if (!body || !gray || !mine || !E::TryGetActorLocation(body, at) || !E::TryGetActorLocation(mine, home)) return;
    E::SetActorLocation(mine, {home.X, home.Y, home.Z + kClearCm});
    E::SetActorLocation(gray, at);
    E::SetActorLocation(gray, {at.X, at.Y, at.Z + 2.f * kClearCm});
    E::SetActorLocation(mine, home);
}

void HostTick(coop::net::Session& s) {
    switch (g_step) {
    case 0:  // the join arm's event begins before slot 1 is in the world, so only the join can tell it
        if (!coop::host_world_settle::Settled()) return;
        if (CurrentArm() == Arm::Join && Locked() != 1) {
            if (s.IsSlotWorldReady(1)) return End(RV::Outcome::Invalid, "slot 1 was in the world before the event began");
            // A fire made while the session still starts is dropped at its dispatch, so it is made again.
            if (Now() - g_putAt < 3000) return;
            g_putAt = Now();
            Fire();
            return;
        }
        return Go(1);
    case 1:
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1))
            return;
        if (CurrentArm() == Arm::Live && !Fire()) return;
        return Go(2);
    case 2:
        if (Locked() != 1) return void(Late("the event's lock of the host's ATV"));
        Say(kLock);
        return Go(3);
    case 3: {
        const uint32_t w = PeerWord(kLockNo, kLockYes);
        if (!w) return void(Late("slot 1's read of its ATV"));
        if (w == kLockNo) return End(RV::Outcome::Fail, "the host's ATV is locked and slot 1's is free");
        if (CurrentArm() == Arm::Join) return End(RV::Outcome::Pass, "the ATV was locked before the join, and slot 1's is locked");
        if (!SpawnGrays()) return End(RV::Outcome::Invalid, "the controller's Spawn did not run");
        g_punches = 0;
        return Go(4);
    }
    case 4:
        if (!g_touched) {
            PutGrayOnGuest();
            return void(Late("slot 1's touch of a Gray"));
        }
        Fact("slot 1's body took a Gray; the host's own player was punched %u time(s)", g_punches);
        Say(kTouch);
        return Go(5);
    case 5: {
        const uint32_t w = PeerWord(kHitNo, kHitYes);
        if (!w) return void(Late("slot 1's word of the touch"));
        if (w == kHitNo || g_punches)
            return End(RV::Outcome::Fail, "slot 1 took a Gray: slot 1 was %s and the host was punched %u time(s)",
                       w == kHitYes ? "knocked down" : "not knocked down", g_punches);
        return Go(6);
    }
    case 6:
        if (Locked() != 0) return void(Late("the event's end"));
        Say(kFree);
        return Go(7);
    case 7: {
        const uint32_t w = PeerWord(kFreeNo, kFreeYes);
        if (!w) return void(Late("slot 1's second read of its ATV"));
        if (w == kFreeNo) return End(RV::Outcome::Fail, "the host's ATV is free again and slot 1's is locked");
        return End(RV::Outcome::Pass, "slot 1's ATV was locked and freed with the host's, and slot 1 alone was knocked down");
    }
    default:
        return;
    }
}

// ---- CLIENT (slot 1) ----
void ClientTick() {
    switch (g_step) {
    case 0:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(1);
    case 1: {
        if (!PeerWord(kLock, kLock)) return;   // the host bounds each of its own steps
        const int locked = Locked();
        if (locked < 0) return End(RV::Outcome::Invalid, "slot 1 has no story ATV to read");
        Fact("its ATV reads %s", locked ? "locked" : "free");
        Say(locked ? kLockYes : kLockNo);
        return Go(2);
    }
    case 2: {
        if (!PeerWord(kTouch, kTouch)) return;
        bool lying = false, dead = false;
        E::ReadMainPlayerRagdollState(coop::players::Registry::Get().Local(), lying, dead);
        Fact("punched %u time(s), lying down %d", g_punches, lying ? 1 : 0);
        Say(g_punches && lying ? kHitYes : kHitNo);
        return Go(3);
    }
    case 3: {
        if (!PeerWord(kFree, kFree)) return;
        const int locked = Locked();
        if (locked < 0) return End(RV::Outcome::Invalid, "slot 1 has no story ATV to read");
        Fact("its ATV reads %s again", locked ? "locked" : "free");
        Say(locked ? kFreeNo : kFreeYes);
        return Go(4);
    }
    default:
        return;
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
        g_markBase = DM::Count(DM::Tag::kGrays);
        const bool punch = sg::WatchName(kRowPunch, kTagPunch, &OnPunch, nullptr);
        const bool touch = !g_host || sg::WatchName(kRowTouch, kTagTouch, nullptr, &OnTouchPost);
        Go(0);
        if (!punch || !touch) return End(RV::Outcome::Invalid, "a watch was refused");
    }
    if (g_ended) return;
    if (PeerWord(kEnded, kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    if (g_host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::gray_drill
