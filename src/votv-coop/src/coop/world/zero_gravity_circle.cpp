// coop/world/zero_gravity_circle.cpp -- see coop/world/zero_gravity_circle.h.

#include "coop/world/zero_gravity_circle.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::zero_gravity_circle {
namespace {

namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowCameraManager, "zero_gravity", L"GameplayStatics", L"GetPlayerCameraManager", Declared);

bool  g_installed = false;
bool  g_refused   = false;
bool  g_armed     = false;
void* g_cameraFn  = nullptr;
// What the answer is matched on: the function whose frame reads the camera and the trigger that runs it.
void* g_caller  = nullptr;
void* g_trigger = nullptr;

R::InstanceOffset g_bounds(L"bounds");

// The guest the event gathers round: the puppet of the lowest slot in the trigger's box, while the host's own player is
// not in it. Null leaves the camera answer, the host's, and `why` says why.
void* GuestInTheBox(void* trigger, int& slot, const char*& why) {
    const int32_t off = g_bounds.Of(trigger);
    void* const box = off < 0 ? nullptr : *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(trigger) + off);
    if (!box || !R::IsLive(box)) {
        why = "the trigger's box not found";
        return nullptr;
    }
    void* const me = PL::Registry::Get().Local();
    if (me && E::IsOverlappingActor(box, me)) {
        why = "the host's stands in its box";
        return nullptr;
    }
    for (int i = 1; i < PL::kMaxPeers; ++i) {
        coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(static_cast<uint8_t>(i));
        if (!rp || !rp->valid() || !rp->HasPose() || !E::IsOverlappingActor(box, rp->GetActor())) continue;
        slot = i;
        why = "the host's is not in its box";
        return rp->GetActor();
    }
    why = "no guest's is in its box either";
    return nullptr;
}

// The post hook on the native, game thread, called back only while armed. The puppet's actor stands in the camera's
// place: gaher asks it for its location and nothing else.
void OnCameraManagerPost(void* /*context*/, void* source, void* /*result*/) {
    if (UH::CurrentCallerFrame().function != g_caller || source != g_trigger) return;
    void* const result = UH::CurrentResult();
    if (!result) return;
    Disarm();
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_circle_off);
    int slot = PL::kPeerIdHost;
    const char* why = "";
    void* const body = GuestInTheBox(g_trigger, slot, why);
    if (body && !s_off) *static_cast<void**>(result) = body;
    UE_LOGI("zero_gravity_circle: the event gathers round slot %d's player (%s)%s", body && !s_off ? slot : 0, why,
            body && s_off ? " -- zero_gravity_circle_off: the guest in the box is passed over" : "");
}

}  // namespace

void Install() {
    if (g_installed || g_refused) return;
    if (!R::FindClass(P::name::GameplayStaticsClass)) return;   // an engine class, asked again next pass until then
    const ue_wrap::facts::Resolved native = ue_wrap::facts::Resolve(kRowCameraManager);
    g_cameraFn = native.Fn();
    if (!native || !UH::InstallPostHook(native, &OnCameraManagerPost, /*armed=*/false)) {
        g_refused = true;
        UE_LOGE("zero_gravity_circle: the camera manager seam did NOT install (%s) -- the event gathers round the host's "
                "camera for the rest of this process",
                g_cameraFn ? "native hook table full" : "the function is not on the class in this build");
        return;
    }
    g_installed = true;
}

void ArmForGather(void* trigger) {
    if (!g_installed) return;
    g_caller = R::FindDispatchFunctionCached(R::ClassOf(trigger), L"gaher");
    if (!g_caller) {
        UE_LOGE("zero_gravity_circle: the event has no gaher in this build -- it gathers round the host's camera");
        return;
    }
    g_trigger = trigger;
    g_armed = UH::SetArmed(g_cameraFn, &OnCameraManagerPost, true);
}

void Disarm() {
    if (!g_armed) return;
    UH::SetArmed(g_cameraFn, &OnCameraManagerPost, false);
    g_armed = false;
}

}  // namespace coop::zero_gravity_circle
