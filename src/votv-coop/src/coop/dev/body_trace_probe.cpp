// coop/dev/body_trace_probe.cpp -- see coop/dev/body_trace_probe.h.

#include "coop/dev/body_trace_probe.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"

#include <cstdint>
#include <string>

namespace coop::dev::body_trace_probe {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
using ue_wrap::FVector;

constexpr float kFromCm = 200.f;     // a line starts this far to the side, outside any pose of the body
constexpr float kAboveCm = 12.f;     // a settled wisp over a standing body's middle
constexpr uint8_t kSets[] = {0, 1, 2, 3};  // WorldStatic, WorldDynamic; the control adds Pawn, PhysicsBody

// What the four lines to one point met.
struct Met {
    int         body = 0, other = 0, nothing = 0, unread = 0;
    std::wstring part;  // the body's component the last of its hits was on
    std::wstring first; // the class of the last other thing
};

Met Trace(void* ctx, void* body, const FVector& middle, const FVector& to, int nSets) {
    static constexpr float kSides[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
    Met met;
    for (const auto& side : kSides) {
        const FVector from{middle.X + side[0] * kFromCm, middle.Y + side[1] * kFromCm, middle.Z + kAboveCm};
        ue_wrap::trace::Hit hit{};
        if (!ue_wrap::trace::LineHitForObjects(ctx, from, to, kSets, nSets, nullptr, 0, &hit)) {
            ++met.unread;
        } else if (!hit.blocked) {
            ++met.nothing;
        } else if (hit.actor == body) {
            ++met.body;
            if (hit.component) met.part = R::ToString(R::NameOf(hit.component));
        } else {
            ++met.other;
            if (hit.actor) met.first = R::ClassNameOf(hit.actor);
        }
    }
    return met;
}

void Line(const char* pose, const wchar_t* point, const char* set, const Met& m) {
    UE_LOGI("[BODY-TRACE] %s, %ls, %s: of 4 lines %d met the body (%ls), %d something else (%ls), %d nothing, %d unread", pose,
            point, set, m.body, m.part.c_str(), m.other, m.first.c_str(), m.nothing, m.unread);
}

}  // namespace

void Say(const char* pose, void* body, void* mesh, void* ctx) {
    FVector middle{};
    if (!body || !ctx || ctx == body || !E::TryGetActorLocation(body, middle)) {
        UE_LOGW("[BODY-TRACE] %s: no body to trace", pose);
        return;
    }
    for (const wchar_t* const point : {L"middle", L"head", L"chest", L"pelvis"}) {
        FVector to = middle;
        if (point[0] != L'm' && (!mesh || !E::GetBoneWorldLocationByName(mesh, point, to))) {
            UE_LOGW("[BODY-TRACE] %s, %ls: the bone did not read", pose, point);
            continue;
        }
        Line(pose, point, "static and dynamic", Trace(ctx, body, middle, to, 2));
        Line(pose, point, "with pawns and physics bodies", Trace(ctx, body, middle, to, 4));
    }
}

}  // namespace coop::dev::body_trace_probe
