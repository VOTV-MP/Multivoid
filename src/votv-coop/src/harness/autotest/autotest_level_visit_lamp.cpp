// harness/autotest/autotest_level_visit_lamp.cpp -- TEST-ONLY: see level_visit_lamp.h.

#include "level_visit_lamp.h"

#include "harness/autotest.h"
#include "disc_drills.h"  // co-located private header: OnGameThread
#include "harness/autotest/peer_signal.h"

#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>

namespace harness::autotest {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
using disc_drill::OnGameThread;

const char* Who() { return IsClientRole() ? "client" : "host"; }
void* Me() { return coop::players::Registry::Get().Local(); }

void* FindLamp() {
    void* cls = OI::ClassByName(L"prop_lamp_C");
    void* lamp = nullptr;
    if (cls)
        OI::ForEachInstance(cls, [](void* ctx, void* o, int32_t) {
            ue_wrap::FVector at{};
            if (!*static_cast<void**>(ctx) && R::IsLive(o) && E::TryGetActorLocation(o, at) &&
                at.Z < coop::level_visit::kVisitFloorZ)
                *static_cast<void**>(ctx) = o;
        }, &lamp);
    return lamp;
}

bool LampLit() {
    bool lit = false;
    OnGameThread([&lit] {
        void* lamp = FindLamp();
        int32_t off = -1;
        uint8_t mask = 0;
        lit = lamp && R::FindBoolProperty(R::ClassOf(lamp), L"active", off, mask) && off >= 0 &&
              (*(static_cast<uint8_t*>(lamp) + off) & mask) != 0;
    });
    return lit;
}

// A step: 0 face it, 1 take it in hand, 2 light it with its own RMB use, 3 put it down with the player's own forceDrop.
void LampStep(int step) {
    OnGameThread([step] {
        void* lamp = FindLamp();
        ue_wrap::FVector at{}, me{};
        if (!lamp || !E::TryGetActorLocation(lamp, at) || !E::TryGetActorLocation(Me(), me)) {
            UE_LOGI("level-visit: %hs LAMP none in the map", Who());
            return;
        }
        const ue_wrap::FVector cam = E::GetCameraLocation();
        const float dx = at.X - cam.X, dy = at.Y - cam.Y, dz = at.Z - cam.Z;
        bool ok = false, collected = false;
        if (step == 1) ok = E::CallMainPlayerHoldObject(Me(), lamp, collected);
        else if (step == 2 || step == 3) {
            void* who = step == 2 ? lamp : Me();
            void* fn = step == 2 ? R::FindFunction(R::ClassOf(lamp), L"playerHandUse_RMB")
                                 : R::FindDispatchFunctionCached(R::ClassOf(Me()), L"forceDrop");
            ue_wrap::ParamFrame pf(fn);
            ok = fn && pf.valid() && (step == 3 || pf.Set<void*>(L"player", Me())) && ue_wrap::Call(who, pf);
        } else if (void* pc = E::GetController(Me())) {
            E::SetControlRotation(pc, {static_cast<float>(std::atan2(dz, std::sqrt(dx * dx + dy * dy)) * 57.2958),
                                       static_cast<float>(std::atan2(dy, dx) * 57.2958), 0.f});
            ok = true;
        }
        UE_LOGI("level-visit: %hs LAMP at (%.0f,%.0f,%.0f) step %d %hs", Who(), at.X, at.Y, at.Z, step,
                ok ? "ran" : "failed");
    });
}

}  // namespace

void LampSequence(bool (*holding)()) {
    LampStep(0);
    harness::screenshot::Capture(L"visit-lamp-faced");
    LampStep(1);
    PS::WaitFor("the lantern in hand", 15, holding, false);
    LampStep(2);
    PS::WaitFor("the lantern lit", 15, &LampLit, false);
    harness::screenshot::Capture(L"visit-lamp-lit");
    LampStep(3);
    PS::WaitFor("the lantern put down", 15, [holding] { return !holding(); }, false);
}

}  // namespace harness::autotest
