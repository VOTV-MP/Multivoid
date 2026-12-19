// coop/dev/command_drill_goto_state.cpp -- see coop/dev/command_drill_goto_state.h.

#include "command_drill_goto_state.h"  // co-located private header

#include "atv_seat.h"  // SitTry (co-located private header)
#include "coop/interactables/atv_sync.h"
#include "coop/player/death_revive.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstring>
#include <memory>

namespace coop::dev::goto_state {
namespace {

namespace D = coop::director;
namespace E = ue_wrap::engine;

constexpr float kSitReachCm = 400.f;   // the director's walk ends this close to the ATV's root

bool g_called = false;               // the verb that puts the player in the state has run
void* g_atv = nullptr;
std::shared_ptr<D::BackgroundWalk> g_walk;
atv_seat::SitTry g_sit;

bool IsDead(void* me) {
    bool ragdoll = false, dead = false;
    return E::ReadMainPlayerRagdollState(me, ragdoll, dead) && dead;
}

// A lethal hit lands and the revive answers it only once the world has settled, the revive is armed and the spawn
// protection is over (the gate the revive drills wait on).
bool DeathArmed(void* me) {
    if (!coop::net_pump::IsWorldSettled() || coop::death_revive::ArmReadyAfterPawnMs() < 0) return false;
    bool invinc = true;
    return E::ReadMainPlayerStartInvinc(me, invinc) && !invinc;
}

Entry EnterRagdoll(void* me, std::string& why) {
    bool ragdoll = false, dead = false;
    if (!g_called) {
        g_called = E::SetMainPlayerRagdollMode(me, true, true, false);
        if (!g_called) why = "ragdollMode did not run";
        return g_called ? Entry::Pending : Entry::Unmeasured;
    }
    return E::ReadMainPlayerRagdollState(me, ragdoll, dead) && ragdoll ? Entry::In : Entry::Pending;
}

Entry EnterDead(void* me, std::string& why) {
    if (!DeathArmed(me)) return Entry::Pending;
    float maxHealth = 0.f;
    if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::MaxHealth, &maxHealth) || maxHealth <= 0.f) {
        why = "max health unread";
        return Entry::Unmeasured;
    }
    if (!E::InvokeAddPlayerDamage(me, 2.f * maxHealth, /*blood=*/true)) {
        why = "the lethal hit did not run";
        return Entry::Unmeasured;
    }
    if (!IsDead(me)) {
        why = "the lethal hit killed nobody";   // an immortal or dreaming player refuses it
        return Entry::Unmeasured;
    }
    return Entry::In;
}

Entry EnterSeated(void* me, int self, std::string& why) {
    if (IsDead(me)) return Entry::Pending;   // the revive of the leg before has not finished
    if (!g_atv) {
        coop::atv_sync::ForEachAnnounceableAtv(
            [](void* ctx, void* actor, const std::wstring&) {
                if (!*static_cast<void**>(ctx)) *static_cast<void**>(ctx) = actor;
            },
            &g_atv);
        if (!g_atv) why = "this world holds no ATV";
        return g_atv ? Entry::Pending : Entry::Unmeasured;
    }
    if (!g_walk && !g_called) {
        ue_wrap::FVector at{};
        ue_wrap::FRotator rot{};
        if (!ue_wrap::atv::GetRootTransform(g_atv, at, rot)) {
            why = "the ATV's root does not read";
            return Entry::Unmeasured;
        }
        g_called = true;
        g_walk = D::StartBackgroundWalk(at, kSitReachCm, kWalkDeadlineS);
        UE_LOGI("[CMD-DRILL] gotostate: walking to the ATV at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z);
    }
    if (g_walk) {
        const int state = g_walk->state.load();
        if (state == 0) return Entry::Pending;
        if (state == 2) {
            const bool unfinished = Unfinished(g_walk.get(), why);
            why = "the walk to the ATV: " + why;
            return unfinished ? Entry::Unmeasured : Entry::Failed;
        }
        g_walk.reset();
    }
    if (!atv_seat::TrySit(me, g_atv, g_sit)) return Entry::Pending;
    if (coop::atv_sync::ActorSeatedBy(static_cast<uint8_t>(self)) != g_atv) {
        why = "the sit did not take";
        return Entry::Unmeasured;
    }
    return Entry::In;
}

}  // namespace

Entry Enter(Subject subject, void* me, int self, std::string& why) {
    switch (subject) {
    case Subject::Stand: return Entry::In;
    case Subject::Ragdoll: return EnterRagdoll(me, why);
    case Subject::Dead: return EnterDead(me, why);
    case Subject::Seated: return EnterSeated(me, self, why);
    }
    return Entry::Unmeasured;
}

void Read(void* me, int self, bool& seated, bool& ragdoll, bool& dead) {
    seated = coop::atv_sync::ActorSeatedBy(static_cast<uint8_t>(self)) != nullptr;
    ragdoll = dead = false;
    E::ReadMainPlayerRagdollState(me, ragdoll, dead);
}

void Leave(Subject subject, void* me) {
    if (subject == Subject::Ragdoll) E::ForceMainPlayerWakeup(me);
}

bool Unfinished(const D::BackgroundWalk* walk, std::string& why) {
    const char* reason = walk && walk->goal.failReason ? walk->goal.failReason : "";
    why = *reason ? std::string("director: ") + reason : "director: did not start";
    return !*reason || std::strcmp(reason, "deadline") == 0 || std::strcmp(reason, "walks_ended") == 0;
}

void Reset() {
    if (g_walk && g_walk->state.load() == 0) D::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_called = false;
    g_sit = atv_seat::SitTry{};
    g_atv = nullptr;
}

}  // namespace coop::dev::goto_state
