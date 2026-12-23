// coop/dev/host_tools_drill_myself.cpp -- see coop/dev/host_tools_drill_shared.h. The Myself tab: the guest's walk away
// from the host and its Teleport back, the host's Unstuck and Restore, and the key catch that Escape ends without closing
// the window.

#include "host_tools_drill_shared.h"

#include "coop/cheats/self_teleport.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ui/cheat_event_binds.h"
#include "ui/host_tools/host_tools_myself.h"
#include "ui/host_tools/host_tools_window.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <string>
#include <vector>

namespace coop::dev::host_tools_drill {
namespace {

namespace CP = ui::cheat_panes;
namespace D  = coop::director;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace Hands = coop::dev::host_tools_drill::input;
namespace MY = ui::host_tools::myself;
namespace RV = coop::rig_verdict;
namespace SL = coop::cheats::self_teleport;
namespace V  = ue_wrap::vitals;
namespace W  = ui::host_tools::window;

constexpr int kHostSlot = 0;
constexpr float kWalkRingCm = 600.f, kWalkReachCm = 100.f;
constexpr int kWalkDeadlineS = 50;
constexpr float kApartCm = 400.f;       // the guest stands at least this far off, so a spawn or a teleport at it tells
constexpr float kBesideCm = 300.f;      // a teleport to a player lands this close to its puppet, flat
constexpr float kHungry = 40.f, kRestored = 99.f;

// This player's place and the other's puppet's, flat apart; false while either does not read.
bool Apart(int slot, float& cm) {
    auto& players = coop::players::Registry::Get();
    coop::RemotePlayer* const other = players.Puppet(static_cast<uint8_t>(slot));
    ue_wrap::FVector here{}, there{};
    if (!other || !players.Local() || !E::TryGetActorLocation(players.Local(), here) ||
        !E::TryGetActorLocation(other->GetActor(), there))
        return false;
    cm = std::sqrt((here.X - there.X) * (here.X - there.X) + (here.Y - there.Y) * (here.Y - there.Y));
    return true;
}

// The guest walks off the host, through the director, so that what later happens at either of them can be told apart.
void WalkAway() {
    if (g.sub == 0) {
        auto& players = coop::players::Registry::Get();
        coop::RemotePlayer* const host = players.Puppet(kHostSlot);
        ue_wrap::FVector there{};
        std::vector<ue_wrap::FVector> stands;
        if (host && E::TryGetActorLocation(host->GetActor(), there))
            stands = D::ReachableStandpoints(players.Local(), there, kWalkRingCm, 1, kWalkReachCm);
        if (stands.empty()) {
            if (++g.ticks > kSlowTicks) Finish(RV::Outcome::Invalid, "no route leads %.0f cm off the host", kWalkRingCm);
            return;
        }
        g.walk = D::StartBackgroundWalk(stands.front(), kWalkReachCm, kWalkDeadlineS);
        g.sub = 1;
        return;
    }
    const int state = g.walk->state.load();
    if (state == 0) return;
    float cm = 0.f;
    if (state != 1 || !Apart(kHostSlot, cm) || cm < kApartCm) {
        Finish(RV::Outcome::Invalid, "the walk away from the host ended %.0f cm from it (state %d)", cm, state);
        return;
    }
    UE_LOGI("host_tools_drill: guest: stands %.0f cm from the host", cm);
    DC::Say(kGuestReady);
    Next();
}

// ---- the self-teleports ---------------------------------------------------------------------------------------------------

// The button's press, with the outcomes as they stood before it.
void PressMove(void* button, const char* what) {
    if (g.sub == 0) {
        const SL::Landings o = SL::Outcomes();
        g.landed = o.landed;
        g.refused = o.refused;
        g.sub = 1;
    }
    if (Press(button, what)) Next();
}

// True once the press's move landed; INVALID when the tool had no floor to land on, which is it working as designed.
bool Landed(const char* what) {
    const SL::Landings o = SL::Outcomes();
    if (o.refused != g.refused) {
        Finish(RV::Outcome::Invalid, "%s found no NavMesh to land on, or the game's teleport failed", what);
        return false;
    }
    return AwaitSlow(o.landed != g.landed, "%s was pressed and no move ran", what);
}

void Teleport() {
    float cm = 0.f;
    if (g.sub == 0 && (!Apart(kHostSlot, cm) || cm < kApartCm)) {
        Finish(RV::Outcome::Invalid, "the guest stands %.0f cm from the host before the Teleport", cm);
        return;
    }
    PressMove(MY::DevTeleportButton(), "the Teleport button");
}

void Teleported() {
    if (!Landed("Teleport")) return;
    if (++g.drawn < kDrawnTicks) return;
    float cm = 0.f;
    if (!Apart(kHostSlot, cm)) {
        Finish(RV::Outcome::Invalid, "the host's puppet or this player has no place");
        return;
    }
    if (cm > kBesideCm) {
        Finish(RV::Outcome::Fail, "after Teleport the guest stands %.0f cm from the host", cm);
        return;
    }
    UE_LOGI("host_tools_drill: guest: Teleport put it %.0f cm from the host", cm);
    Next();
}

void UnstuckLanded() {
    if (!Landed("Unstuck")) return;
    void* const local = coop::players::Registry::Get().Local();
    const ue_wrap::FVector target = SL::Outcomes().target;
    ue_wrap::FVector at{};
    const float half = local ? E::GetActorCharacterHalfHeight(local) : 0.f;
    if (!local || !(half > 0.f) || !E::TryGetActorLocation(local, at)) {
        Finish(RV::Outcome::Invalid, "this player's place or capsule does not read");
        return;
    }
    const float off = std::sqrt((at.X - target.X) * (at.X - target.X) + (at.Y - target.Y) * (at.Y - target.Y) +
                                (at.Z - target.Z) * (at.Z - target.Z));
    if (off > half) {
        Finish(RV::Outcome::Fail, "after Unstuck the body stands %.0f cm from the landing point", off);
        return;
    }
    UE_LOGI("host_tools_drill: host: Unstuck moved the body to its landing point, %.0f cm off", off);
    Next();
}

// ---- the vitals -------------------------------------------------------------------------------------------------------------

void VitalSteps(Step step) {
    float food = 0.f;
    switch (step) {
    case Step::Hurt:
        if (!V::Write(V::Field::Food, kHungry) || !V::Read(V::Field::Food, &food) || food > kHungry + 1.f) {
            Finish(RV::Outcome::Invalid, "the food could not be lowered (it reads %.0f)", food);
            return;
        }
        Next();
        return;
    case Step::HealPress:
        if (Press(MY::DevRestoreButton(), "the Restore button")) Next();
        return;
    case Step::Healed: {
        const bool read = V::Read(V::Field::Food, &food);
        if (!AwaitSlow(read && food > kRestored, "Restore was pressed and the food reads %.0f", food)) return;
        UE_LOGI("host_tools_drill: host: Restore brought the food back to %.0f", food);
        Next();
        return;
    }
    default:
        return;
    }
}

// ---- the key catch --------------------------------------------------------------------------------------------------------

// A catch begun for the window: Escape ends it and the window stays; the next catch takes F8, once.
void CatchSteps(Step step) {
    switch (step) {
    case Step::CatchBegin:
        if (::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_SHIFT) < 0 || ::GetKeyState(VK_MENU) < 0) return;
        CP::BeginEventBindCapture(kEvent, CP::CaptureOwner::Window);
        if (CP::ReadBindView().capturing != kEvent) {
            Finish(RV::Outcome::Invalid, "no key catch began for %s", kEvent);
            return;
        }
        Posted(Hands::Key(VK_ESCAPE));
        Next();
        return;
    case Step::CatchEscape:
        if (!Await(CP::ReadBindView().capturing.empty(), "Escape was posted and the key catch goes on")) return;
        Next();
        return;
    case Step::CatchKept:
        if (++g.ticks < kFollowTicks) return;   // a window that also read the Escape would have closed by now
        if (!W::IsOpen()) {
            Finish(RV::Outcome::Fail, "Escape ended the key catch and closed the window too");
            return;
        }
        Next();
        return;
    case Step::CatchAgain:
        g.acceptedBase = CP::ReadEventBindStats().accepted;
        CP::BeginEventBindCapture(kEvent, CP::CaptureOwner::Window);
        g.bound = true;
        Posted(Hands::Key(VK_F8));
        Next();
        return;
    case Step::Bound: {
        const CP::EventBindStats s = CP::ReadEventBindStats();
        if (!Await(s.accepted == g.acceptedBase + 1 && CP::EventBindText(kEvent) == "F8",
                   "F8 posted into a catch bound '%s' %u times", CP::EventBindText(kEvent).c_str(),
                   s.accepted - g.acceptedBase))
            return;
        if (++g.ticks < kFollowTicks) return;   // a second bind of the same press would have come by now
        if (CP::ReadEventBindStats().accepted != g.acceptedBase + 1 || !W::IsOpen()) {
            Finish(RV::Outcome::Fail, "one F8 bound %u times, or closed the window",
                   CP::ReadEventBindStats().accepted - g.acceptedBase);
            return;
        }
        CP::ClearEventBind(kEvent);
        g.bound = false;
        UE_LOGI("host_tools_drill: host: Escape ended the catch, F8 bound once, the window stood");
        Next();
        return;
    }
    default:
        return;
    }
}

}  // namespace

void MyselfStep(Step step) {
    switch (step) {
    case Step::WalkAway: WalkAway(); return;
    case Step::DrawnMyself:
        if (++g.ticks < kDrawnTicks) return;
        Drawn("Myself");
        Next();
        return;
    case Step::Teleport: Teleport(); return;
    case Step::Teleported: Teleported(); return;
    case Step::PressMyself:
        if (Press(TabButton("Myself"), "the Myself tab")) Next();
        return;
    case Step::DrawnMyselfTab: DrawnStep("Myself"); return;
    case Step::Unstuck: PressMove(MY::DevUnstuckButton(), "the Unstuck button"); return;
    case Step::UnstuckLanded: UnstuckLanded(); return;
    case Step::Hurt:
    case Step::HealPress:
    case Step::Healed: VitalSteps(step); return;
    case Step::CatchBegin:
    case Step::CatchEscape:
    case Step::CatchKept:
    case Step::CatchAgain:
    case Step::Bound: CatchSteps(step); return;
    default: return;
    }
}

}  // namespace coop::dev::host_tools_drill
