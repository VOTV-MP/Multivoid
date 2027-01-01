// coop/dev/rows_drill_slapper.cpp -- the slapper step of the creature rows' drill, the host's alone: an arirSlapper_C
// stood in the base's room, the host walked outside it. It must walk out, slap the host and be gone; one that leaves with
// no slap given beside the host fails. What it reads of itself is written each second, so that one that stays says why.
// A time bound only says INVALID.

#include "rows_drill_internal.h"  // what the halves share (src-local)

#include "coop/dev/director/director.h"  // StartBackgroundWalk
#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"

#include <windows.h>

#include <memory>
#include <string>

namespace coop::dev::rows_drill::detail {
namespace {

namespace AF = ue_wrap::arir_follower;
namespace DR = coop::director;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace ST = coop::dev::drill_stage;
using ue_wrap::FVector;

constexpr wchar_t kPath[] = L"/Game/objects/arirSlapper.arirSlapper_C";
constexpr FVector kRoom{4200.f, -1900.f, 6190.f};     // in the base, where one stayed for a quarter of an hour
constexpr FVector kOutside{-2509.f, -3432.f, 6130.f};  // where its host's player stood meanwhile
constexpr float kLeftCm = 1000.f;
constexpr float kReachedCm = 200.f;
constexpr int kWatchS = 240;
constexpr float kOutsideCm = 200.f;
constexpr int kWalkS = 240;

// How far it came, each said once as it happens. Its flag also goes up when it gives up and runs, so the flag alone is no
// slap: `slapped` is the flag first seen up beside the host.
struct Way {
    bool left = false, reached = false, spent = false, slapped = false;
};

// The host's player walks out by the director, which starts it at the base's bed when that is nearer.
bool WalkOut() {
    std::shared_ptr<DR::BackgroundWalk> walk;
    TU::OnGT([&] { walk = DR::StartBackgroundWalk(kOutside, kOutsideCm, kWalkS, false, nullptr, false); });
    if (!walk) return false;
    if (!TU::Poll("the host's walk out of the base", kWalkS + 5, [&] { return walk->state.load() != 0; })) {
        DR::CancelBackgroundWalk(*walk);
        return false;
    }
    return walk->state.load() == 1;
}

std::string Flag(void* body, const wchar_t* name) {
    bool on = false;
    return ReadBool(body, name, on) ? (on ? "1" : "0") : "?";
}

std::string Move(void* pawn) {
    uint8_t status = 0;
    return pawn && ue_wrap::engine::ReadMoveStatus(pawn, &status) ? std::to_string(status) : "?";
}

void Say(void* body, const FVector& at, float toHost) {
    int32_t errors = -1;
    ReadInt(body, L"safeErrors", errors);
    void* held = nullptr;
    AF::ReadThrowingProp(body, held);
    UE_LOGI("rows: slapper at (%.0f, %.0f, %.0f), %.0f cm from the host: canMove=%hs wholePath=%hs toADoor=%hs "
            "toAThing=%hs slapped=%hs failedWalks=%d holds=%d walk=%hs routeWalk=%hs",
            at.X, at.Y, at.Z, toHost, Flag(body, L"canMove").c_str(), Flag(body, L"isInRad").c_str(),
            Flag(body, L"movingToADoor").c_str(), Flag(body, L"findingProp").c_str(), Flag(body, L"slapped").c_str(),
            errors, held && R::IsLive(held) ? 1 : 0, Move(body).c_str(), Move(Property(body, L"subPawn")).c_str());
}

// True once it is gone.
bool Look(const Body& slapper, Way& way) {
    static uint64_t s_said = 0;
    void* const body = Live(slapper);
    if (!body) return true;
    FVector at{}, host{};
    if (!E::TryGetActorLocation(body, at) || !E::TryGetActorLocation(Me(), host)) return false;
    const float toHost = Cm(at, host);
    if (const uint64_t now = ::GetTickCount64(); now - s_said >= 1000) {
        s_said = now;
        Say(body, at, toHost);
    }
    if (!way.left && Cm(at, kRoom) > kLeftCm) {
        way.left = true;
        UE_LOGI("rows: the slapper left the room");
    }
    if (!way.reached && toHost < kReachedCm) {
        way.reached = true;
        UE_LOGI("rows: the slapper reached the host");
    }
    bool spent = false;
    if (!way.spent && AF::ReadSlapped(body, spent) && spent) {
        way.spent = true;
        way.slapped = toHost < kReachedCm;
        UE_LOGI("rows: the slapper's one slap is spent, %.0f cm from the host", toHost);
    }
    return false;
}

}  // namespace

bool SlapperHost() {
    if (!WalkOut()) {
        TU::Invalid("the host's walk out of the base did not arrive");
        return false;
    }
    Body slapper;
    bool stood = false;
    TU::OnGT([&] {
        if (!ST::GuardSelf(true)) return;
        void* actor = nullptr;
        stood = ST::StandAt(kSlapper, kPath, kRoom, actor);
        if (actor) slapper.ref.Set(actor);
    });
    Way way;
    const bool gone = stood && TU::Poll("the slapper to be gone", kWatchS, [&] { return Look(slapper, way); });
    Remove(slapper);
    TU::OnGT([] { ST::GuardSelf(false); });
    const char* const at = way.slapped   ? "after its slap"
                           : way.reached ? "beside the host, with no slap"
                           : way.left    ? "on its way to the host"
                                         : "in the room";
    if (!stood) TU::Invalid("no slapper could be stood in the base's room");
    else if (!gone) TU::Invalid("the slapper stayed %hs", at);
    else if (!way.slapped) TU::Fail("the slapper was gone %s: it gave the host no slap", at);
    return gone && way.slapped;
}

}  // namespace coop::dev::rows_drill::detail
