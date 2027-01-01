// coop/dev/rows_drill_pair.cpp -- the followpair step of the creature rows' drill: one following Ariral held between the
// host's player and the guest's. Its rob pass meets the first player its overlap answers; the step reads who that is,
// lays them down and requires that the other is met, and that the look goes on after it. Before that, the guest's copy
// must show the same material as the host's body and be no more hidden. Red arm: follower_red=first. See
// coop/dev/rows_drill.h.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/follower_host.h"
#include "coop/dev/director/director.h"  // StartBackgroundWalk
#include "coop/player/player_damage.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace PD = coop::player_damage;
namespace AF = ue_wrap::arir_follower;
namespace DR = coop::director;
namespace FH = coop::follower_host;
namespace FI = ue_wrap::field_io;
namespace E  = ue_wrap::engine;
using ue_wrap::FVector;

constexpr wchar_t  kPath[] = L"/Game/objects/npc/npc_arirFollower.npc_arirFollower_C";
constexpr float    kApartCm = 120.f;      // the two players, with the creature between them in reach of both
constexpr float    kWalkReachCm = 40.f;
constexpr int      kWalkS = 120;
constexpr uint32_t kStuckPasses = 5;      // this many passes that met the lying one and nobody else are the fault

Body g_f;

// This player laid down, and kept down until Rise. Off the game thread.
bool LieDown() {
    TU::OnGT([] {
        E::SetMainPlayerAutoRagdollGetup(Me(), false);
        E::SetMainPlayerRagdollMode(Me(), true, true, false);
    });
    return TU::Poll("this player to lie down", 20, [] {
        bool down = false, dead = false;
        return E::ReadMainPlayerRagdollState(Me(), down, dead) && down;
    });
}

bool Rise() {
    TU::OnGT([] {
        E::SetMainPlayerAutoRagdollGetup(Me(), true);
        E::ForceMainPlayerWakeup(Me());
    });
    return OnFeet();
}

// The creature held between the two. Game thread.
void Hold() {
    FVector mine{}, theirs{};
    void* const creature = Live(g_f);
    if (!creature || !E::TryGetActorLocation(Me(), mine) || !E::TryGetActorLocation(ST::Puppet(), theirs)) return;
    E::SetActorLocation(creature, {(mine.X + theirs.X) / 2, (mine.Y + theirs.Y) / 2, (mine.Z + theirs.Z) / 2});
}

// Who its overlap answers: 0 the host first, 1 the guest first, -1 not both. Game thread.
int FirstOfBoth() {
    void* about[8];
    const int32_t n = Live(g_f) ? AF::PlayersWithinReach(Live(g_f), about, 8) : 0;
    int32_t me = -1, guest = -1;
    for (int32_t i = 0; i < n; ++i) {
        if (about[i] == Me()) me = i;
        if (about[i] == ST::Puppet()) guest = i;
    }
    return me < 0 || guest < 0 ? -1 : (me < guest ? 0 : 1);
}

bool Slapped(bool spent) {
    bool wrote = false;
    TU::OnGT([&] { wrote = Live(g_f) && FI::WriteBoolProperty(Live(g_f), L"slapped", spent); });
    if (!wrote) TU::Invalid("the ariral's `slapped` could not be written");
    return wrote;
}

// The host's player walks to its own side of the guest, kApartCm off. Off the game thread.
bool WalkBeside() {
    std::shared_ptr<DR::BackgroundWalk> walk;
    TU::OnGT([&] {
        FVector at{}, mine{};
        if (!ST::Puppet() || !E::TryGetActorLocation(ST::Puppet(), at) || !E::TryGetActorLocation(Me(), mine)) return;
        TU::Heal();
        const float x = mine.X - at.X, y = mine.Y - at.Y, apart = std::hypot(x, y);
        const float k = apart > 1.f ? kApartCm / apart : 0.f;
        walk = DR::StartBackgroundWalk({at.X + (k > 0.f ? x * k : kApartCm), at.Y + y * k, at.Z}, kWalkReachCm, kWalkS);
    });
    if (!walk) return false;
    if (!TU::Poll("the walk to the guest", kWalkS + 5, [&] { return walk->state.load() != 0; }))
        DR::CancelBackgroundWalk(*walk);
    return walk->state.load() == 1;
}

// The host beside the guest, both on the ground, the creature between them with its punch held back.
bool Stage() {
    if (!TU::Asked("follow stand", 90) || !TU::Asked("follow take none", 90)) return false;
    std::string fault = WalkBeside() && OnFeet() ? GroundFault() : "it did not walk to the guest";
    if (!fault.empty()) {
        TU::Invalid("the host's player: %s", fault.c_str());
        return false;
    }
    return Raise(kFollower, kPath, g_f, &ST::Puppet) && Slapped(true);
}

bool SameLook() {
    std::wstring worn;
    bool hidden = true;
    TU::OnGT([&] {
        worn = AF::WornMaterial(Live(g_f));
        hidden = AF::IsHidden(Live(g_f));
    });
    UE_LOGI("rows: the host's ariral wears '%ls' and is %hs", worn.c_str(), hidden ? "HIDDEN" : "shown");
    return TU::Asked(TU::Text("follow look %ls %d", worn.c_str(), hidden ? 1 : 0), 60);
}

bool Judge() {
    int first = -1;
    if (!TU::Poll("both players within the ariral's reach", 30, [&] {
            Hold();
            return (first = FirstOfBoth()) >= 0;
        })) {
        TU::Invalid("the ariral never had both players within its reach");
        return false;
    }
    UE_LOGI("rows: the first the ariral meets is the %hs's player, who lies down now", first == 0 ? "host" : "guest");
    if (first == 0 ? !LieDown() : !TU::Asked("follow faint", 60)) {
        TU::Invalid("the first player did not lie down");
        return false;
    }
    // The pass itself must have seen them down, still the first of the two.
    uint32_t lying = 0, met = 0, delivered = 0;
    TU::OnGT([&] { lying = FH::LyingPasses(); });
    if (!TU::Poll("the ariral to meet the one lying down", 30, [&] {
            Hold();
            return FirstOfBoth() == first && FH::LyingPasses() != lying;
        })) {
        TU::Invalid("the one lying down was not the first the ariral met any more");
        return false;
    }
    TU::OnGT([&] {
        lying = FH::LyingPasses();
        met = FH::OtherMeetings();
        delivered = PD::DeliveredCount();
    });
    if (!Slapped(false)) return false;
    bool punched = false;
    TU::Poll("the ariral to meet the other player", 60, [&] {
        Hold();
        AF::ReadSlapped(Live(g_f), punched);
        return punched || FH::LyingPasses() - lying >= kStuckPasses;
    });
    uint32_t meetings = 0, hits = 0;
    TU::OnGT([&] {
        meetings = FH::OtherMeetings() - met;
        hits = PD::DeliveredCount() - delivered;
        lying = FH::LyingPasses() - lying;
    });
    UE_LOGI("rows: punched=%d, meetings of another than the first=%u, delivered to the guest=%u, passes by the one down=%u",
            punched ? 1 : 0, meetings, hits, lying);
    if (!punched) {
        if (lying >= kStuckPasses) TU::Fail("the ariral stood before the player lying down and never met the other");
        else TU::Invalid("the ariral's look for players did not run");
        return false;
    }
    if (meetings == 0) {
        TU::Invalid("the one punched was the first it met");
        return false;
    }
    if (hits != (first == 0 ? 1u : 0u)) {
        TU::Fail("the punch went to the wrong player");
        return false;
    }
    TU::OnGT([&] { lying = FH::LyingPasses(); });
    if (TU::Poll("the ariral to look for players again", 30, [&] {
            Hold();
            return FH::LyingPasses() - lying >= 2;
        }))
        return true;
    TU::Invalid("the ariral met nobody again within 30 s of the punch");
    return false;
}

std::string Look(std::istringstream& args) {
    std::string wornThere;
    int hiddenThere = 0;
    args >> wornThere >> hiddenThere;
    std::string out = "INVALID the guest has no ariral";
    TU::Poll("the guest's copy of the ariral", 30, [&] {
        const std::vector<void*> all = InstancesOf(kFollower);
        if (all.empty()) return false;
        const std::string worn = TU::Text("%ls", AF::WornMaterial(all[0]).c_str());
        const bool hidden = AF::IsHidden(all[0]);
        UE_LOGI("rows: the guest's ariral wears '%hs' and is %hs", worn.c_str(), hidden ? "HIDDEN" : "shown");
        if (worn == "?") return false;  // unread here: nothing to compare
        out = worn == wornThere && hidden == (hiddenThere != 0)
                  ? std::string("ok")
                  : TU::Text("FAIL the guest's ariral wears %hs, hidden %d; the host's %hs, hidden %d", worn.c_str(),
                             hidden ? 1 : 0, wornThere.c_str(), hiddenThere);
        return out == "ok";
    });
    return out;
}

}  // namespace

bool PairHost() {
    const bool ok = Stage() && SameLook() && Judge();
    Remove(g_f);
    g_f = Body{};
    Rise();
    return ok && TU::Asked("follow rise", 90);
}

std::string PairGuest(const std::string& what, std::istringstream& args) {
    if (what == "faint") return LieDown() ? "ok" : "INVALID the guest did not lie down";
    if (what == "rise") return Rise() ? "ok" : "INVALID the guest did not stand up";
    if (what == "look") return Look(args);
    return {};
}

}  // namespace coop::dev::rows_drill::detail
