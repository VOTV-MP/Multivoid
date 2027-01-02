// coop/player/body_pointer.cpp -- see coop/player/body_pointer.h.

#include "coop/player/body_pointer.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::body_pointer {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;

constexpr uint8_t kPointerChannel = 4;   // ECC_Camera, WidgetInteraction's TraceChannel as the game sets it
constexpr uint8_t kIgnore = 0;

struct Part {
    ue_wrap::CachedObjRef comp;
    uint8_t was = 0;
};
std::vector<Part> g_through;   // what lets the pointer through now, with its own answer
bool g_in = false;

// The drill's red arms.
enum class Red : uint8_t { Off, Stay, Keep, Late };
Red RedArm() {
    static const Red red = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::body_pointer_red);
        return v == "stay" ? Red::Stay : v == "keep" ? Red::Keep : v == "late" ? Red::Late : Red::Off;
    }();
    return red;
}

void* CapsuleOf(void* actor) {
    static R::InstanceOffset s_off(L"CapsuleComponent");
    const int32_t off = s_off.Of(actor);
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(actor) + off) : nullptr;
}

int LetThrough(void* actor) {
    if (!actor || !R::IsLive(actor)) return 0;
    int n = 0;
    void* const comps[3] = {CapsuleOf(actor), ue_wrap::puppet::GetNativeBodyMeshComponent(actor),
                            ue_wrap::puppet::GetMeshPlayerVisibleComponent(actor)};
    for (void* comp : comps) {
        const int was = comp && R::IsLive(comp) ? E::GetCollisionResponseToChannel(comp, kPointerChannel) : -1;
        if (was <= kIgnore) continue;
        if (!E::SetCollisionResponseToChannel(comp, kPointerChannel, kIgnore)) {
            UE_LOGW("body_pointer: a body's answer to the pointer could not be set -- it can take a click on a screen behind it");
            continue;
        }
        Part part;
        part.comp.Set(comp);
        part.was = static_cast<uint8_t>(was);
        g_through.push_back(part);
        ++n;
    }
    return n;
}

}  // namespace

void InScreen(bool in) {
    if (in == g_in) return;
    g_in = in;
    if (in) {
        if (RedArm() == Red::Stay) return;
        int parts = 0;
        for (uint8_t slot = 0; slot < coop::net::kMaxPeers; ++slot)
            if (coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot); rp && rp->valid()) parts += LetThrough(rp->GetActor());
        UE_LOGI("body_pointer: in a screen, %d parts of the other bodies let the pointer through", parts);
        return;
    }
    for (Part& part : g_through)
        if (part.comp.Alive() && RedArm() != Red::Keep) E::SetCollisionResponseToChannel(part.comp.Raw(), kPointerChannel, part.was);
    g_through.clear();
}

void OnBodyMade(void* actor) {
    if (g_in && RedArm() != Red::Stay && RedArm() != Red::Late) LetThrough(actor);
}

void OnDisconnect() { InScreen(false); }

}  // namespace coop::body_pointer
