// coop/dev/event_cue_drill_saucer.cpp -- the drop saucers of the event cue drill: which event bears an arm's saucer and
// which classes it may be, so that an arm is judged by its own saucer and by no other. See event_cue_drill_detail.h.

#include "coop/dev/event_cue_drill_detail.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>

namespace coop::dev::event_cue_drill::detail {
namespace {

constexpr int32_t kMost = 16;
constexpr const wchar_t* kAny[] = {L"ufoDropper_body_C", L"ufoDropper_car_C", L"ufoDropper_tank_C", L"ufoDropper_pig_C"};
constexpr const wchar_t* kTank[] = {L"ufoDropper_tank_C"};
constexpr const wchar_t* kBoar[] = {L"ufoDropper_pig_C"};

struct Kinds {
    const wchar_t* const* names;
    int n;
};

Kinds KindsOf(Arm arm) {
    if (arm == Arm::SaucerTank) return {kTank, 1};
    if (arm == Arm::SaucerBoar) return {kBoar, 1};
    return {kAny, 4};
}

}  // namespace

bool IsSaucer(Arm arm) { return arm == Arm::Saucer || arm == Arm::SaucerTank || arm == Arm::SaucerBoar; }

const char* SaucerEvent(Arm arm) {
    if (arm != Arm::SaucerTank && arm != Arm::SaucerBoar) return "fallbody_0";
    // The eventer read the game's combat rule as its world began, and its graystank picks the saucer by what it kept.
    void* eventer[1];
    if (ue_wrap::world_instances::Find(L"trigger_eventer_C", eventer, 1) != 1 ||
        !ue_wrap::field_io::WriteBoolProperty(eventer[0], L"combat", arm == Arm::SaucerTank))
        return nullptr;
    return "graystank";
}

void* SaucerNear(Arm arm, const ue_wrap::FVector& at) {
    void* pick = nullptr;
    float best = 3.4e38f;
    const Kinds kinds = KindsOf(arm);
    for (int k = 0; k < kinds.n; ++k) {
        void* found[kMost];
        const int32_t n = ue_wrap::world_instances::Find(kinds.names[k], found, kMost);
        for (int32_t i = 0; i < n; ++i) {
            ue_wrap::FVector p{};
            if (!found[i] || !ue_wrap::engine::TryGetActorLocation(found[i], p)) continue;
            const float d = std::hypot(p.X - at.X, p.Y - at.Y, p.Z - at.Z);
            if (d >= best) continue;
            best = d;
            pick = found[i];
        }
    }
    return pick;
}

}  // namespace coop::dev::event_cue_drill::detail
