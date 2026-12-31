// coop/world/zero_gravity_camera.cpp -- see coop/world/zero_gravity_camera.h.

#include "coop/world/zero_gravity_camera.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>

namespace coop::zero_gravity_camera {
namespace {

namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowCameraManager, "zero_gravity", L"GameplayStatics", L"GetPlayerCameraManager", Declared);
UE_FACT_FN(kRowForward, "zero_gravity", L"Actor", L"GetActorForwardVector", Declared);

bool  g_installed = false;
bool  g_refused   = false;
bool  g_armed     = false;
void* g_cameraFn  = nullptr;
void* g_forwardFn = nullptr;
// What the answer is matched on: the function whose frame reads the camera and the trigger that runs it.
void* g_caller  = nullptr;
void* g_trigger = nullptr;
// Who answers: a photo's taker, or null for the gather, whose circle is chosen at the read.
void* g_body = nullptr;
// Where the photo's taker aims, the answer to the test's "which way does the camera face".
ue_wrap::FVector g_aim{};

R::InstanceOffset g_bounds(L"bounds");

constexpr uint8_t kPawn[1] = {2};   // lib_obj.obj_pawn: the one object type the event asks its box for
constexpr int32_t kMaxPawns = 256;  // creatures are pawns too, and the answer is not filtered by class

// The guest the event gathers round: the puppet of the lowest slot in the trigger's box, while the host's own player is
// not in it. The box is asked as the event asks it before it starts (BoxOverlapActors over the box's place and extent):
// the component keeps no overlaps of its own. Null leaves the camera's answer, the host's, and `why` says why.
void* GuestInTheBox(void* trigger, int& slot, const char*& why) {
    const int32_t off = g_bounds.Of(trigger);
    void* const box = off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(trigger) + off);
    ue_wrap::FVector at{}, half{};
    if (!box || !E::TryGetComponentLocation(box, at) || !E::TryGetScaledBoxExtent(box, half)) {
        why = "the trigger's box did not read";
        return nullptr;
    }
    void* found[kMaxPawns] = {};
    int32_t count = 0;
    if (!ue_wrap::trace::BoxOverlapActors(trigger, at, half, kPawn, 1, nullptr, 0, found, kMaxPawns, &count)) {
        why = "the trigger's box was not asked";
        return nullptr;
    }
    const auto inside = [&](void* actor) { return actor && std::find(found, found + count, actor) != found + count; };
    if (inside(PL::Registry::Get().Local())) {
        why = "the host's stands in its box";
        return nullptr;
    }
    for (int i = 1; i < PL::kMaxPeers; ++i) {
        coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(static_cast<uint8_t>(i));
        if (!rp || !rp->valid() || !rp->HasPose() || !inside(rp->GetActor())) continue;
        slot = i;
        why = "the host's is not in its box";
        return rp->GetActor();
    }
    why = "no guest's is in its box either";
    return nullptr;
}

// The photo test's other read, on the puppet that stands for the camera: a standing puppet holds its body while its head
// turns and never pitches, so its own forward is not where the guest looks.
void OnForwardPost(void* context, void* source, void* /*result*/) {
    if (context != g_body || source != g_trigger || UH::CurrentCallerFrame().function != g_caller) return;
    void* const result = UH::CurrentResult();
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_aim_off);
    if (result && !s_off) *static_cast<ue_wrap::FVector*>(result) = g_aim;
}

// The post hook on the camera read, game thread, called back only while armed. The puppet's actor stands in the camera's
// place: gaher asks it for its location, the photo's test for its location and its forward vector.
void OnCameraManagerPost(void* /*context*/, void* source, void* /*result*/) {
    if (UH::CurrentCallerFrame().function != g_caller || source != g_trigger) return;
    void* const result = UH::CurrentResult();
    if (!result) return;
    if (g_body) {   // a photo: the forward read follows, so the caller disarms
        *static_cast<void**>(result) = g_body;
        return;
    }
    Disarm();
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_circle_off);
    int slot = PL::kPeerIdHost;
    const char* why = "";
    void* const body = GuestInTheBox(g_trigger, slot, why);
    if (body && !s_off) *static_cast<void**>(result) = body;
    UE_LOGI("zero_gravity_camera: the event gathers round slot %d's player (%s)%s", body && !s_off ? slot : 0, why,
            body && s_off ? " -- zero_gravity_circle_off: the guest in the box is passed over" : "");
}

bool Arm(void* trigger, const wchar_t* caller, void* body) {
    if (!g_installed) return false;
    g_caller = R::FindDispatchFunctionCached(R::ClassOf(trigger), caller);
    if (!g_caller) {
        UE_LOGE("zero_gravity_camera: the event has no %ls in this build -- its camera read there is the host's",
                caller);
        return false;
    }
    g_trigger = trigger;
    g_body = body;
    g_armed = UH::SetArmed(g_cameraFn, &OnCameraManagerPost, true);
    return g_armed;
}

}  // namespace

void Install() {
    if (g_installed || g_refused) return;
    if (!R::FindClass(P::name::GameplayStaticsClass)) return;   // an engine class, asked again next pass until then
    const ue_wrap::facts::Resolved native = ue_wrap::facts::Resolve(kRowCameraManager);
    g_cameraFn = native.Fn();
    const ue_wrap::facts::Resolved forward = ue_wrap::facts::Resolve(kRowForward);
    g_forwardFn = forward.Fn();
    if (!native || !forward || !UH::InstallPostHook(native, &OnCameraManagerPost, /*armed=*/false) ||
        !UH::InstallPostHook(forward, &OnForwardPost, /*armed=*/false)) {
        g_refused = true;
        UE_LOGE("zero_gravity_camera: the camera manager seam did NOT install (%s) -- the event gathers round the "
                "host's camera and judges no guest's photo for the rest of this process",
                g_cameraFn && g_forwardFn ? "native hook table full" : "a function is not on its class in this build");
        return;
    }
    g_installed = true;
}

void ArmForGather(void* trigger) { Arm(trigger, L"gaher", nullptr); }

bool ArmForPhoto(void* trigger, void* body, const ue_wrap::FVector& aim) {
    if (!body || !Arm(trigger, L"ExecuteUbergraph_trigger_agrav", body)) return false;
    g_aim = aim;
    if (UH::SetArmed(g_forwardFn, &OnForwardPost, true)) return true;
    Disarm();
    return false;
}

void Disarm() {
    if (!g_armed) return;
    UH::SetArmed(g_cameraFn, &OnCameraManagerPost, false);
    UH::SetArmed(g_forwardFn, &OnForwardPost, false);
    g_armed = false;
}

}  // namespace coop::zero_gravity_camera
