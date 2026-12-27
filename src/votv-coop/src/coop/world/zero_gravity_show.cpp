// coop/world/zero_gravity_show.cpp -- see coop/world/zero_gravity_show.h.
//
// What the event's script does on its own trigger, 0.9.0n. Begin: cloak(true), which plays the ship's fade; the
// PointLight attached to player 0's camera manager's root (every rule KeepRelative, welded) and made visible; the hum
// (arirHover_Cue) activated. End: the hum deactivated, the PointLight destroyed, cloak(false), which reverses the fade.
// The rest of the script (the props, their gravity) is the host's alone. A photo of the ship is judged by the trigger's
// photoTaken, which the game binds to the local player's photos; a guest's reaches it through OnGuestPhoto.

#include "coop/world/zero_gravity_show.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/photo_flash_sync.h"
#include "coop/world/zero_gravity_camera.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::zero_gravity_show {
namespace {

namespace E = ue_wrap::engine;
namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

std::atomic<N::Session*> g_session{nullptr};
ue_wrap::CachedObjRef g_shownOn;   // CLIENT: the trigger whose show runs here
bool g_running = false;            // HOST: the event runs

// [dev] zero_gravity_show_off: the red arm. The host sends no cue.
bool SendOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_show_off);
    return s_off;
}

// The object index's own list of the class (one placed trigger), never a walk of the object array.
void* Trigger() {
    void* one[1];
    return ue_wrap::world_instances::Find(L"trigger_agrav_C", one, 1) > 0 ? one[0] : nullptr;
}

// A component the trigger holds in a member; null when the member does not read or its component is gone.
void* Part(void* trigger, R::InstanceOffset& member) {
    const int32_t off = member.Of(trigger);
    if (off < 0) return nullptr;
    void* const part = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(trigger) + off);
    return part && R::IsLive(part) ? part : nullptr;
}

R::InstanceOffset g_light(L"PointLight");
R::InstanceOffset g_hum(L"arirHover_Cue");

bool Cloak(void* trigger, bool forward) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trigger), L"cloak"));
    return f.valid() && f.Set<bool>(L"forward", forward) && ue_wrap::Call(trigger, f);
}

void Begin() {
    if (g_shownOn.Get()) return;
    void* const trigger = Trigger();
    if (!trigger) {
        UE_LOGW("zero_gravity_show: the host's event began, and this world has no trigger -- not shown");
        return;
    }
    g_shownOn.Set(trigger);
    const bool cloaked = Cloak(trigger, true);
    void* const light = Part(trigger, g_light);
    void* const hum = Part(trigger, g_hum);
    bool attached = false;
    if (light) {
        void* const camera = ue_wrap::world_singleton::Find(P::name::PlayerCameraManagerClass);
        attached = camera && E::AttachComponentKeepRelative(light, E::RootComponentOf(camera), true);
        E::SetSceneComponentVisibility(light, true, false);
    }
    const bool hums = hum && ue_wrap::component_calls::SetActive(hum, true, false);
    if (!light || !hum)
        UE_LOGW("zero_gravity_show: the trigger's %s not found -- the event shows without it",
                !light && !hum ? "light and hum are" : !light ? "light is" : "hum is");
    UE_LOGI("zero_gravity_show: the host's event began, shown here too (cloak ran=%d, light on the camera=%d, hum=%d)",
            cloaked ? 1 : 0, attached ? 1 : 0, hums ? 1 : 0);
}

void End() {
    void* const trigger = g_shownOn.Get();
    g_shownOn.Reset();
    if (!trigger) return;
    if (void* const hum = Part(trigger, g_hum)) ue_wrap::component_calls::SetActive(hum, false, false);
    if (void* const light = Part(trigger, g_light)) E::DestroyComponent(light, trigger);
    const bool cloaked = Cloak(trigger, false);
    UE_LOGI("zero_gravity_show: the event ended, the show goes here too (cloak ran=%d)", cloaked ? 1 : 0);
}

void OnWorldChanged() noexcept {
    g_shownOn.Reset();
    g_running = false;
}

bool Send(N::Session& s, bool begins, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueZeroGravity;
    p.x = begins ? 1.f : 0.f;
    return slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                    : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
}

// HOST: a guest's photo the host accepted. The game's photoTaken asks whether the camera faces the ship and then gives
// 15 reputation, once per loaded world, shared with the host's own photo. The puppet that answers for the camera stands
// level, so the guest's aim, pitch included, is judged here first.
void OnGuestPhoto(int slot) {
    if (!g_running) return;
    void* const trigger = Trigger();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    ue_wrap::FVector eye{}, ship{};
    if (!trigger || !rp || !rp->TryGetEyePosition(eye) || !E::TryGetActorLocation(trigger, ship)) {
        UE_LOGW("zero_gravity_show: slot %d's photo not judged -- refused: the trigger, its place or the guest's eye "
                "did not read", slot);
        return;
    }
    const ue_wrap::FVector aim = rp->GetLatestAimDirection();
    const float dx = ship.X - eye.X, dy = ship.Y - eye.Y, dz = ship.Z - eye.Z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float dot = d > 0.f ? (aim.X * dx + aim.Y * dy + aim.Z * dz) / d : 0.f;
    static const bool s_aimOff = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_aim_off);
    if (!s_aimOff && dot <= 0.f) {
        UE_LOGI("zero_gravity_show: slot %d's photo, dot %.2f to the ship -- refused: it faces away", slot, dot);
        return;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trigger), L"photoTaken"));
    const bool called = f.valid() && coop::zero_gravity_camera::ArmForPhoto(trigger, rp->GetActor()) &&
                        ue_wrap::Call(trigger, f);
    coop::zero_gravity_camera::Disarm();
    UE_LOGI("zero_gravity_show: slot %d's photo, dot %.2f to the ship -- %s", slot, dot,
            called ? "the trigger's photoTaken called" : "refused: its photoTaken could not be called for this guest");
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static const bool s_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChanged);
    (void)s_listening;
    coop::photo_flash_sync::SetAcceptedListener(&OnGuestPhoto);
}

void OnHostCloak(bool begins) {
    g_running = begins;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    const bool sent = !SendOff() && s && s->connected() && s->role() == N::Role::Host && Send(*s, begins, -1);
    UE_LOGI("zero_gravity_show: the event %s on the host (cue sent=%d)", begins ? "began" : "ended", sent ? 1 : 0);
}

void SendJoin(int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host || !g_running || SendOff()) return;
    const bool sent = Send(*s, true, slot);
    UE_LOGI("zero_gravity_show: the running event to joiner slot %d (cue sent=%d)", slot, sent ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueZeroGravity) return false;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Client) return true;
    if (p.x > 0.5f)
        Begin();
    else
        End();
    return true;
}

void OnDisconnect() {
    End();
    g_running = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::zero_gravity_show
