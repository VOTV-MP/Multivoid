// coop/dev/guest_acts_drill_sack.cpp -- the guest's acts drill's sack steps (see coop/dev/guest_acts_drill.h): the guest takes the
// sack off the drone on its pad by its menu (action 7 is the menu's second entry while the drone holds a sack), then carries it
// back under the drone's hook. A new world's drone stands at its depot, far off, so the host calls it by the console's own verb.

#include "guest_acts_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/interactables/drone_call_intent.h"
#include "coop/net/session.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/drone.h"
#include "ue_wrap/devices/drone_console.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstring>
#include <optional>

namespace coop::dev::guest_acts_drill::detail::sack {
namespace {

namespace DK = ue_wrap::drone_console;
namespace DR = ue_wrap::drone;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

constexpr const wchar_t* kSackCls = L"prop_dronesack_C";
constexpr float kDroneReachCm = 250.f;
constexpr float kSackReachCm = 150.f;
constexpr float kAwayCm = 500.f;
constexpr int kDropSackEntry = 1;       // the drone's menu while it holds a sack: 0 is its inventory, 1 takes the sack off
constexpr uint64_t kMeetMs = 20000;     // the carried sack aimed at the hook; past it the drone never met it

bool HasSack(void* drone) { return drone && (DR::ReadFxBits(drone) & DR::kFxHasSack) != 0; }

// Landed on its pad: the game lets it take off again.
bool OnPad(void* drone) { return (DR::ReadFxBits(drone) & DR::kFxArrived) != 0; }

bool HookPlace(void* drone, ue_wrap::FVector& at) {
    const int32_t off = drone ? R::FindPropertyOffset(R::ClassOf(drone), L"sackPhys") : -1;
    void* comp = nullptr;
    if (off >= 0) std::memcpy(&comp, static_cast<const uint8_t*>(drone) + off, sizeof(comp));
    return comp && R::IsLive(comp) && E::TryGetComponentLocation(comp, at);
}

// ---- the host ----
enum class H : int { Start, Landing, Pressed, OffRest, OffRead, Hang, OnRest, OnRead };
uint32_t g_sacks0 = 0;

// ---- the guest ----
enum class G : uint8_t { Idle, WalkDrone, AimDrone, ReadOff, WalkSack, Grab, WalkAway, WalkBack, Meet, ReadOn };
G g_g = G::Idle;
uint64_t g_gMs = 0;
Walk g_walk;
coop::director::AimFan g_fan;
std::optional<coop::director::AimedGrab> g_grab;
ue_wrap::CachedObjRef g_sack;
ue_wrap::FVector g_hook{};

void Go(G g) {
    g_g = g;
    g_gMs = Now();
}

}  // namespace

bool Host(coop::net::Session& s, const Heard* heard) {
    void* const drone = DR::Find();
    switch (static_cast<H>(Step())) {
    case H::Start:
        Phase("sack_off");
        if (!drone || !HasSack(drone)) { Miss(s, "the host's world holds no drone with its sack"); return false; }
        if (!OnPad(drone)) {
            void* console = nullptr;
            if (DK::LiveConsoles(&console, 1) <= 0 || !DK::TriggerFly(console)) {
                Miss(s, "the drone's call did not dispatch");
                return false;
            }
            UE_LOGI("%s sack_off: the host called its drone", kTag);
        }
        Next(static_cast<int>(H::Landing));
        return false;
    case H::Landing:   // no landing within the step's bound is INVALID
        if (!drone || !OnPad(drone)) return false;
        UE_LOGI("%s sack_off: the host's drone stands on its pad, %s", kTag, HasSack(drone) ? "with its sack" : "with no sack");
        if (!HasSack(drone)) { Miss(s, "the drone landed with no sack"); return false; }
        g_sacks0 = CountOf(kSackCls);
        Send(s, Word::Unhook);
        Next(static_cast<int>(H::Pressed));
        return false;
    case H::Pressed:
        if (heard && heard->word == Word::Pressed) Next(static_cast<int>(H::OffRest));
        return false;
    case H::OffRest: {
        if (In() < kRestMs) return false;
        const uint32_t made = CountOf(kSackCls) - g_sacks0;
        UE_LOGI("%s sack_off: the host's drone holds %s sack, %u sack(s) more in the host's world", kTag,
                HasSack(drone) ? "its" : "no", made);
        if (HasSack(drone)) { Fail(s, "the host's drone still holds its sack"); return false; }
        if (made != 1) { Fail(s, "the host's world does not hold one sack more"); return false; }
        Send(s, Word::ReadSack);
        Next(static_cast<int>(H::OffRead));
        return false;
    }
    case H::OffRead:
        if (heard && heard->word == Word::SackRead) {
            Phase("sack_on");
            Send(s, Word::Hang);
            Next(static_cast<int>(H::Hang));
        }
        return false;
    case H::Hang:
        if (heard && heard->word == Word::Hung) Next(static_cast<int>(H::OnRest));
        return false;
    case H::OnRest: {
        if (In() < kRestMs) return false;
        const uint32_t left = CountOf(kSackCls);
        UE_LOGI("%s sack_on: the host's drone holds %s sack, %u sack(s) in the host's world", kTag, HasSack(drone) ? "its" : "no",
                left);
        if (!HasSack(drone)) { Fail(s, "the host's drone did not take the sack back"); return false; }
        if (left != g_sacks0) { Fail(s, "the host's world still holds the sack"); return false; }
        Send(s, Word::ReadHung);
        Next(static_cast<int>(H::OnRead));
        return false;
    }
    case H::OnRead:
        return heard && heard->word == Word::HungRead;
    }
    return false;
}

void GuestWord(coop::net::Session& s, Word w, uint32_t) {
    void* const drone = DR::Find();
    ue_wrap::FVector at{};
    switch (w) {
    case Word::Unhook:
        if (!drone || !E::TryGetActorLocation(drone, at)) return GuestMiss(s, Why::NoDrone);
        g_walk.Start(at, kDroneReachCm, false, drone);
        return Go(G::WalkDrone);
    case Word::ReadSack:
        return Go(G::ReadOff);
    case Word::Hang: {
        void* all[4];
        ue_wrap::FVector hookAt{};
        if (Instances(kSackCls, all, 4) < 1 || !E::TryGetActorLocation(all[0], at)) return GuestMiss(s, Why::NoCopy);
        if (!HookPlace(drone, hookAt)) return GuestMiss(s, Why::NoDrone);
        g_sack.Set(all[0]);
        g_hook = hookAt;
        g_walk.Start(at, kSackReachCm, false, all[0]);
        return Go(G::WalkSack);
    }
    case Word::ReadHung:
        return Go(G::ReadOn);
    default:
        return;
    }
}

void GuestTick(coop::net::Session& s) {
    void* const me = Me();
    void* const drone = DR::Find();
    // The sack is gone from the guest's world once the host's drone took its copy, on whichever leg.
    if ((g_g == G::WalkAway || g_g == G::WalkBack || g_g == G::Meet) && !g_sack.Alive()) {
        g_walk.Stop();
        Send(s, Word::Hung);
        return Go(G::Idle);
    }
    switch (g_g) {
    case G::Idle:
        return;
    case G::WalkDrone:
        if (g_walk.State() == 0) return;
        if (g_walk.State() == 2) { GuestMiss(s, Why::NoWalk); return Go(G::Idle); }
        g_fan = coop::director::AimFan();
        return Go(G::AimDrone);
    case G::AimDrone: {
        ue_wrap::FVector at{};
        if (!drone || !E::TryGetActorLocation(drone, at)) { GuestMiss(s, Why::NoDrone); return Go(G::Idle); }
        const bool aimed = E::ReadMainPlayerHitActor(me) == drone && E::MainPlayerHasSelectedAction(me);
        const auto state = g_fan.Tick(me, at, aimed);
        if (state == coop::director::AimFan::State::Working) return;
        if (state == coop::director::AimFan::State::Failed) { GuestMiss(s, Why::NoAim); return Go(G::Idle); }
        const uint64_t sent = coop::drone_call_intent::SentCount();
        if (!E::CallMainPlayerSetActionIndex(me, kDropSackEntry) || !E::CallMainPlayerUseSelectedAction(me)) {
            GuestMiss(s, Why::NoAim);
            return Go(G::Idle);
        }
        if (coop::drone_call_intent::SentCount() == sent) GuestFail(s, Why::PressSentNothing);
        else Send(s, Word::Pressed);
        return Go(G::Idle);
    }
    case G::ReadOff: {
        const uint32_t sacks = CountOf(kSackCls);
        if (sacks > 1) { GuestFail(s, Why::TwoSacks); return Go(G::Idle); }
        if (sacks == 1 && drone && !HasSack(drone)) {
            Send(s, Word::SackRead);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) {
            UE_LOGW("%s the guest reads %u sack(s), its drone %s one", kTag, sacks, HasSack(drone) ? "holds" : "lacks");
            GuestMiss(s, Why::NeverRead);
            return Go(G::Idle);
        }
        return;
    }
    case G::WalkSack:
        if (g_walk.State() == 0) return;
        if (g_walk.State() == 2 || !g_sack.Alive()) { GuestMiss(s, Why::NoWalk); return Go(G::Idle); }
        g_grab.emplace(me, g_sack.Get());
        return Go(G::Grab);
    case G::Grab: {
        const auto state = g_grab->Tick();
        if (state == coop::director::GrabState::Working) return;
        g_grab.reset();
        ue_wrap::FVector from{}, at{};
        if (state == coop::director::GrabState::Failed || !g_sack.Alive() || !E::TryGetActorLocation(g_sack.Get(), from) ||
            !drone || !E::TryGetActorLocation(drone, at)) {
            GuestMiss(s, Why::NoGrab);
            return Go(G::Idle);
        }
        // A way out from under the drone first, so that the way back brings the sack into the hook's box anew.
        float dx = from.X - at.X, dy = from.Y - at.Y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.f) { dx /= len; dy /= len; } else { dx = 1.f; dy = 0.f; }
        g_walk.Start({from.X + dx * kAwayCm, from.Y + dy * kAwayCm, from.Z}, kSackReachCm, true);
        return Go(G::WalkAway);
    }
    case G::WalkAway:
        if (g_walk.State() == 0) return;
        if (g_walk.State() == 2) { GuestMiss(s, Why::NoWalk); return Go(G::Idle); }
        g_walk.Start(g_hook, kSackReachCm, true);
        return Go(G::WalkBack);
    case G::WalkBack:
        if (g_walk.State() == 0) return;
        if (g_walk.State() == 2) { GuestMiss(s, Why::NoWalk); return Go(G::Idle); }
        return Go(G::Meet);
    case G::Meet:
        Look(g_hook);
        if (Now() - g_gMs > kMeetMs) { GuestMiss(s, Why::NeverMet); return Go(G::Idle); }
        return;
    case G::ReadOn: {
        const uint32_t sacks = CountOf(kSackCls);
        if (sacks > 0) { GuestFail(s, Why::GhostSack); return Go(G::Idle); }
        if (drone && HasSack(drone)) {
            Send(s, Word::HungRead);
            return Go(G::Idle);
        }
        if (Now() - g_gMs > kGuestBoundMs) { GuestMiss(s, Why::NeverRead); return Go(G::Idle); }
        return;
    }
    }
}

void Reset() {
    g_walk.Stop();
    g_grab.reset();
    g_sack.Reset();
    g_g = G::Idle;
    g_sacks0 = 0;
}

}  // namespace coop::dev::guest_acts_drill::detail::sack
