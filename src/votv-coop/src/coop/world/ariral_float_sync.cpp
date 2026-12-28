// coop/world/ariral_float_sync.cpp -- see coop/world/ariral_float_sync.h.
//
// 0.9.0n. trigger_agrav_C::runTrigger waits for a player in its box, breaks a random generator, and 5 s later runs
// cloak(true) (its shimmer), gathers the props within 100 m of the camera into `comps`, hangs `pointLight` on the camera,
// starts `arirHover_cue`, and takes the bodies one per Delay: gravity off, 10 cm/s up, a random spin. 5 to 7 s after the
// last it gives each its gravity back, one per tick, then stops the hum, destroys the light and runs cloak(false).
// Each Delay's end enters the graph with no Blueprint caller; its tick and its other functions enter it with one.

#include "coop/world/ariral_float_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::ariral_float_sync {
namespace {

namespace CC = ue_wrap::component_calls;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PD = coop::prop_drive_host;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCloak, "world.ariral_float_sync", L"trigger_agrav_C", L"cloak", Declared);
UE_FACT_FN(kRowGraph, "world.ariral_float_sync", L"trigger_agrav_C", L"ExecuteUbergraph_trigger_agrav", Declared);
constexpr int kTag = 0x464C4F54;  // 'FLOT'

constexpr const wchar_t* kTrigger = L"trigger_agrav_C";
constexpr int32_t kMaxBodies = 8192;  // past any gather: a count beyond it is not read as one

std::atomic<N::Session*> g_session{nullptr};
// HOST: the props the float has lifted, until it is over, by address, each held by its slot too: one float lifts hundreds.
std::unordered_map<void*, ue_wrap::CachedObjRef> g_lifted;

// [dev] The drill's red arms, each on the host.
bool Red(const char* arm) {
    static const std::string s_red = coop::config::ResolveEnum(::coop::config_registry::rows::float_red);
    return s_red == arm;
}

N::Session* AsRole(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->role() == role ? s : nullptr;
}

void* TriggerHere() {
    void* one[1] = {};
    return ue_wrap::world_instances::Find(kTrigger, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

void* ObjectOf(void* owner, R::InstanceOffset& field) {
    const int32_t off = owner ? field.Of(owner) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(owner) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}
void* HumOf(void* trigger) {
    static R::InstanceOffset sHum{L"arirHover_cue"};
    return ObjectOf(trigger, sHum);
}
void* LightOf(void* trigger) {
    static R::InstanceOffset sLight{L"pointLight"};
    return ObjectOf(trigger, sLight);
}

// A prop no peer holds has no row to ride.
bool HasElement(void* prop) {
    const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
    return eid != coop::element::kInvalidId && eid != 0u;
}

// HOST: a step of the float: the bodies it lifted, read off the trigger's own gather and each body's gravity. All of them are
// held until its last step, which stops the hum: they drop one a tick, and one that has landed is knocked on by the next.
void Step(void* trigger) {
    void* const hum = HumOf(trigger);
    bool on = false;
    if (hum && CC::IsActive(hum, on) && !on) {
        for (const auto& [at, held] : g_lifted)
            if (void* const prop = held.Get()) PD::Release(prop, Red("settle") ? PD::CoastCause::Verb : PD::CoastCause::Floated);
        g_lifted.clear();
        return;
    }
    static R::InstanceOffset sComps{L"comps"};
    const int32_t off = sComps.Of(trigger);
    if (off < 0) return;
    const uint8_t* const arr = static_cast<const uint8_t*>(trigger) + off;
    void* const* const comps = *reinterpret_cast<void* const* const*>(arr);
    const int32_t n = *reinterpret_cast<const int32_t*>(arr + sizeof(void*));
    if (!comps || n <= 0 || n > kMaxBodies) return;
    for (int32_t i = 0; i < n; ++i) {
        void* const body = comps[i];
        if (!body || !R::IsLive(body) || E::IsComponentGravityEnabled(body) || !E::IsComponentSimulatingPhysics(body)) continue;
        void* const prop = R::OuterOf(body);
        if (!prop) continue;
        ue_wrap::CachedObjRef& held = g_lifted[prop];
        if (held.Get() == prop) continue;
        held.Set(prop);
        // One in a hand is refused, and coasts from the hand's let-go.
        if (HasElement(prop) && !Red("props")) PD::Claim(prop, "ariral float");
    }
}

void OnGraphPost(const sg::Call& call) {
    if (!call.callerFunction && call.object && AsRole(N::Role::Host)) Step(call.object);
}

void SendCue(N::Session& s, uint32_t cue, void* trigger, int slot) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(trigger, at);  // the level's own on every machine: the place is for the payload's sake
    const N::EventCuePayload p{cue, at.X, at.Y, at.Z};
    const bool sent = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                               : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("ariral_float: the float's show %s, to slot %d%s", cue == kCueBegin ? "begins" : "ends", slot,
            sent ? "" : " -- NOT SENT");
}

void OnCloakPost(const sg::Call& call) {
    N::Session* const s = AsRole(N::Role::Host);
    if (!s || !s->connected() || !call.object || !call.locals || Red("show")) return;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(call.function, L"forward", off, mask) || off < 0) return;
    SendCue(*s, (call.locals[off] & mask) != 0 ? kCueBegin : kCueEnd, call.object, -1);
}

bool CallCloak(void* trigger, bool forward) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trigger), L"cloak"));
    return f.valid() && f.Set<bool>(L"forward", forward) && ue_wrap::Call(trigger, f);
}

bool SetVisible(void* light, bool on) {
    ue_wrap::ParamFrame f(light ? R::FindDispatchFunctionCached(R::ClassOf(light), L"SetVisibility") : nullptr);
    return f.valid() && f.Set<bool>(L"bNewVisibility", on) && f.Set<bool>(L"bPropagateToChildren", false) &&
           ue_wrap::Call(light, f);
}

// The game's own attachment: every rule KeepRelative, so the light hangs off the camera as it hung off the trigger.
bool HangOnCamera(void* light) {
    void* const camera = ue_wrap::world_singleton::Find(ue_wrap::profile::name::PlayerCameraManagerClass);
    void* const root = camera ? E::RootComponentOf(camera) : nullptr;
    ue_wrap::ParamFrame f(light && root ? R::FindDispatchFunctionCached(R::ClassOf(light), L"K2_AttachToComponent") : nullptr);
    return f.valid() && f.Set<void*>(L"Parent", root) && ue_wrap::Call(light, f);
}

// CLIENT.
void Show(bool on) {
    void* const trigger = TriggerHere();
    if (!trigger) {
        if (on) UE_LOGW("ariral_float: this world has no trigger to show the float on");
        return;
    }
    void* const light = LightOf(trigger);
    void* const hum = HumOf(trigger);
    const bool shimmer = CallCloak(trigger, on);
    const bool lit = (!on || HangOnCamera(light)) && SetVisible(light, on);
    const bool hums = hum && CC::SetActive(hum, on, false);
    UE_LOGI("ariral_float: the float's show %s here (shimmer=%d light=%d hum=%d)", on ? "begins" : "ends",
            shimmer ? 1 : 0, lit ? 1 : 0, hums ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_asked = false;
    if (s_asked) return;
    s_asked = true;
    if (!sg::WatchName(kRowGraph, kTag, nullptr, &OnGraphPost))
        UE_LOGE("ariral_float: the gate refused the watch on the float's graph -- a guest's props do not float");
    if (!sg::WatchName(kRowCloak, kTag, nullptr, &OnCloakPost))
        UE_LOGE("ariral_float: the gate refused the watch on the float's cloak -- a guest sees no show");
}

void SendJoin(int slot) {
    N::Session* const s = AsRole(N::Role::Host);
    if (!s || Red("join")) return;
    void* const trigger = TriggerHere();
    void* const hum = HumOf(trigger);
    bool on = false;
    if (hum && CC::IsActive(hum, on) && on) SendCue(*s, kCueBegin, trigger, slot);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueBegin && p.cueId != kCueEnd) return false;
    if (AsRole(N::Role::Client)) Show(p.cueId == kCueBegin);
    return true;
}

void OnDisconnect() {
    g_lifted.clear();
    g_session.store(nullptr, std::memory_order_release);
}

namespace dev {

std::vector<void*> Lifted() {
    std::vector<void*> out;
    for (const auto& [at, held] : g_lifted)
        if (void* const prop = held.Get()) out.push_back(prop);
    return out;
}

bool Showing() {
    void* const trigger = TriggerHere();
    void* const light = LightOf(trigger);
    void* const hum = HumOf(trigger);
    bool hums = false;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!light || !hum || !CC::IsActive(hum, hums) || !hums) return false;
    return R::FindBoolProperty(R::ClassOf(light), L"bVisible", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(light)[off] & mask) != 0;
}

}  // namespace dev

}  // namespace coop::ariral_float_sync
