#include "coop/interactables/laptop_parts.h"
#include "coop/dev/laptop_part_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_sound.h"
#include "coop/props/trash_channel.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/facts/function_row.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace coop::laptop_parts {
namespace {

namespace E = ue_wrap::engine;
namespace L = ue_wrap::laptop;
namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using Action = net::LaptopEquipmentAction;
using ue_wrap::FRotator;
using ue_wrap::FVector;
constexpr uint8_t kCount = static_cast<uint8_t>(L::EquipmentPart::Count);
constexpr uint8_t kFree = net::kLaptopEquipmentFree;
constexpr uint64_t kSampleMs = 50;
constexpr uint64_t kWatchRetryMs = 5000;      // a refused pickupObject watch is asked again this often
constexpr uint64_t kNotReadySayMs = 30000;    // a host not ready this long says why, once
constexpr uint64_t kParkCheckMs = 250;        // a client's copies are checked for simulation this often
constexpr float kBaseArmCm = 200.f;
constexpr net::IntentBudget kGrabBudget{4.f, 4.f};
static_assert(kCount == net::kLaptopEquipmentCount);

UE_FACT_FN(kPickup, "laptop_parts", L"mainPlayer_C", L"pickupObject", Declared);

struct Quat {
    float x{}, y{}, z{}, w{1.f};
};
Quat ToQuat(const FRotator& rot) {
    Quat q;
    E::RotatorToQuat(rot.Pitch, rot.Yaw, rot.Roll, q.x, q.y, q.z, q.w);
    return q;
}
Quat Inverse(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
Quat Compose(const Quat& a, const Quat& b) {
    return {a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
            a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
            a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
            a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z};
}

struct Hold {
    ue_wrap::CachedObjRef puppet;
    ue_wrap::CachedObjRef actor;
    uint16_t request{};
    uint8_t part{kFree};
    float depth{};
    Quat inView;
    net::IntentBucket budget;
};
std::array<Hold, net::kMaxPeers> g_holds;
net::RefusalTally g_refusals{"laptop_parts"};

struct Mirror {
    ue_wrap::CachedObjRef body;
    bool simulated{};
    uint8_t holder{kFree};
};
std::array<Mirror, kCount> g_mirrors;
struct PublishedLayout {
    net::LaptopEquipmentStatePayload state{};
    bool sent{};
};
std::array<PublishedLayout, net::kMaxPeers> g_published;
uint64_t g_nextSample{};
bool g_hostReady{};
bool g_haveState{};
bool g_appliedState{};
net::LaptopEquipmentStatePayload g_pendingState{};

uint64_t g_notReadySince{};
bool g_notReadySaid{};
net::LaptopEquipmentStatePayload g_lastApplied{};
uint64_t g_nextParkCheck{};
uint32_t g_reparked{};

uint16_t g_request{};
uint8_t g_wanted{kFree};
uint8_t g_confirmed{kFree};
bool g_pending{};

bool Disabled() {
    static const bool off = config::ResolveFlag(config_registry::rows::laptop_part_hold_off);
    return off;
}

uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void* Part(uint8_t part) { return L::EquipmentActor(static_cast<L::EquipmentPart>(part)); }

uint8_t PartOf(void* actor) {
    if (!L::OwnsEquipmentActor(actor)) return kFree;
    for (uint8_t i = 0; i < kCount; ++i)
        if (Part(i) == actor) return i;
    return kFree;
}

uint8_t HostHolder(void* actor) {
    if (E::IsMainPlayerGrabbing(players::Registry::Get().Local(), actor)) return 0;
    for (uint8_t slot = 1; slot < net::kMaxPeers; ++slot)
        if (g_holds[slot].actor.Get() == actor) return slot;
    return kFree;
}

bool ValidPose(const net::LaptopEquipmentPose& pose) {
    if (pose.holder != kFree && pose.holder >= net::kMaxPeers) return false;
    net::PropPoseSnapshot p{};
    p.x = pose.x; p.y = pose.y; p.z = pose.z;
    p.pitch = pose.pitch; p.yaw = pose.yaw; p.roll = pose.roll;
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && net::PropPoseInBounds(p);
}

bool ReadState(net::LaptopEquipmentStatePayload& state) {
    for (uint8_t i = 0; i < kCount; ++i) {
        void* const actor = Part(i);
        FVector loc{};
        FRotator rot{};
        if (!actor || !E::TryGetActorLocation(actor, loc) || !E::TryGetActorRotation(actor, rot)) return false;
        state.parts[i] = {loc.X, loc.Y, loc.Z, ue_wrap::NormalizeAxis(rot.Pitch),
                          ue_wrap::NormalizeAxis(rot.Yaw), ue_wrap::NormalizeAxis(rot.Roll), HostHolder(actor)};
        if (!ValidPose(state.parts[i])) return false;
    }
    return true;
}

bool MoveMirror(void* actor, const net::LaptopEquipmentPose& pose) {
    const FVector at{pose.x, pose.y, pose.z};
    const FRotator rot{pose.pitch, pose.yaw, pose.roll};
    const bool moved = E::SetActorLocation(actor, at);
    const bool rotated = E::SetActorRotation(actor, rot);
    // The setters may report no movement for a body already at the requested transform.
    if (!moved) {
        FVector actual{};
        if (!E::TryGetActorLocation(actor, actual) || std::fabs(actual.X - at.X) > 0.1f ||
            std::fabs(actual.Y - at.Y) > 0.1f || std::fabs(actual.Z - at.Z) > 0.1f) return false;
    }
    if (!rotated) {
        FRotator actual{};
        if (!E::TryGetActorRotation(actor, actual)) return false;
        const Quat a = ToQuat(actual), b = ToQuat(rot);
        if (std::fabs(a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w) < 0.99999f) return false;
    }
    return true;
}

bool ApplyState(const net::LaptopEquipmentStatePayload& state) {
    std::array<void*, kCount> actors{}, bodies{};
    for (uint8_t i = 0; i < kCount; ++i) {
        actors[i] = Part(i);
        bodies[i] = actors[i] ? E::RootComponentOf(actors[i]) : nullptr;
        if (!bodies[i]) return false;
    }
    for (uint8_t i = 0; i < kCount; ++i) {
        auto& mirror = g_mirrors[i];
        if (mirror.body.Get() != bodies[i]) {
            mirror.body.Set(bodies[i]);
            mirror.simulated = E::IsComponentSimulatingPhysics(bodies[i]);
        }
        if (E::IsComponentSimulatingPhysics(bodies[i]) && !E::SetComponentSimulatePhysics(bodies[i], false)) return false;
        const auto& pose = state.parts[i];
        if (!MoveMirror(actors[i], pose)) return false;
        if (pose.holder != kFree && pose.holder != mirror.holder) {
            prop_sound::PlayUseClick(actors[i]);
            prop_sound::PlayGrabSound(actors[i]);
        }
        mirror.holder = pose.holder;
    }
    return true;
}

// CLIENT: a copy something here set simulating again (the host sends only on change, so it would stay wrong).
bool AnyCopySimulating() {
    for (const auto& mirror : g_mirrors)
        if (void* body = mirror.body.Get(); body && E::IsComponentSimulatingPhysics(body)) return true;
    return false;
}

// HOST: not ready yet; past kNotReadySayMs the reason is said once, since every client's grab is refused meanwhile.
void NoteNotReady(const char* why) {
    const uint64_t now = NowMs();
    if (!g_notReadySince) g_notReadySince = now;
    if (g_notReadySaid || now - g_notReadySince < kNotReadySayMs) return;
    g_notReadySaid = true;
    UE_LOGW("laptop_parts: the host's equipment lane is not ready after %llu s -- %s; clients use the parts natively "
            "until it is", static_cast<unsigned long long>((now - g_notReadySince) / 1000u), why);
}

uint64_t LayoutDigest(const net::LaptopEquipmentStatePayload& state) {
    return blob_chunks::Fnv64(reinterpret_cast<const uint8_t*>(&state), sizeof(state));
}

void PublishLayout(net::Session& s, int slot, const net::LaptopEquipmentStatePayload& state) {
    auto& last = g_published[slot];
    if (last.sent && std::memcmp(&state, &last.state, sizeof(state)) == 0) return;
    if (!s.SendReliableToSlot(slot, net::ReliableKind::LaptopEquipmentState, &state, sizeof(state))) return;
    if (!last.sent)
        UE_LOGI("laptop_parts: sent equipment layout %016llx to slot %d", LayoutDigest(state), slot);
    last = {state, true};
}

RemotePlayer* LivePuppet(net::Session& s, uint8_t slot) {
    if (!s.IsSlotWorldReady(slot)) return nullptr;
    auto* player = players::Registry::Get().Puppet(slot);
    return player && player->valid() && player->GetHealth() > 0.f && !player->IsRagdollDisplayed() ? player : nullptr;
}

void Answer(net::Session& s, uint8_t slot, uint16_t request, bool held) {
    const net::LaptopEquipmentAnswerPayload answer{request, static_cast<uint8_t>(held)};
    s.SendReliableToSlot(slot, net::ReliableKind::LaptopEquipmentAnswer, &answer, sizeof(answer));
}

bool WritePickupHit(RemotePlayer& remote, const FVector& eye, void* actor, ue_wrap::ParamFrame& params) {
    const FVector aim = remote.GetLatestAimDirection();
    const FVector end{eye.X + aim.X*kBaseArmCm, eye.Y + aim.Y*kBaseArmCm, eye.Z + aim.Z*kBaseArmCm};
    return ue_wrap::trace::WriteUseArmHit(remote.GetActor(), eye, end, actor, params, L"hitResult");
}

const char* RefusalToStartHold(net::Session& s, uint8_t slot, Hold& hold, uint8_t part) {
    auto* const remote = LivePuppet(s, slot);
    void* const actor = Part(part);
    if (!remote) return "the player has no living puppet";
    if (!remote->HasPose()) return "the puppet has no received pose";
    if (!actor || HostHolder(actor) != kFree || hold.actor.Get()) return "the equipment or hand is unavailable";
    if (!element::IntentTarget::ForClientIntent(s, slot, kBaseArmCm).Authorize(actor)) return "the part is out of reach";

    void* const pawn = remote->GetActor();
    void* const handle = E::ReadMainPlayerGrabHandle(pawn);
    void* const body = E::RootComponentOf(actor);
    E::MainPlayerGrabState grab{};
    FVector eye{};
    FRotator rot{};
    if (!handle || !body || !E::ReadMainPlayerGrabState(pawn, grab) || grab.grabbingActor || grab.holdingActor ||
        E::ReadPhysicsHandleGrabbedComponent(handle) || !E::ReadMainPlayerCameraLocation(pawn, eye) ||
        !E::TryGetActorRotation(actor, rot)) return "the puppet's grab setup is unavailable";

    const auto pickup = ue_wrap::facts::Resolve(kPickup);
    ue_wrap::ParamFrame params(pickup.Fn());
    if (!WritePickupHit(*remote, eye, actor, params))
        return "the part is outside the host's use trace";
    if (!E::CallMainPlayerPickupFromUseTrace(pawn, params) ||
        E::ReadPhysicsHandleGrabbedComponent(handle) != body) {
        E::ReleaseMainPlayerGrabIfHolding(pawn, actor);
        return "the native pickup declined to attach the handle";
    }
    if (!E::ReadMainPlayerGrabState(pawn, grab) || !E::SetComponentTickEnabled(handle, true)) {
        E::ReleaseMainPlayerGrabIfHolding(pawn, actor);
        return "the native handle could not start ticking";
    }
    hold.puppet.Set(pawn);
    hold.actor.Set(actor);
    hold.part = part;
    hold.depth = grab.grabLen;
    hold.inView = Compose(Inverse(ToQuat(remote->GetSyncedAimRotation())), ToQuat(rot));
    prop_sound::PlayUseClick(actor);
    prop_sound::PlayGrabSound(actor);
    UE_LOGI("laptop_parts: host grabbed part %u for slot %u", part, slot);
    return nullptr;
}

void Throw(void* pawn, void* actor) {
    FVector at{};
    void* const body = E::RootComponentOf(actor);
    if (!body || !E::GetComponentCenterOfMass(body, at)) return;
    ue_wrap::ParamFrame trace(R::FindDispatchFunctionCached(R::ClassOf(pawn), L"traceThrow"));
    // The native fire action uses the grabbed body's centre for both origins and the camera trajectory.
    if (!trace.Set(L"weaponLocation", at) || !trace.Set(L"cameraLocation", at) || !ue_wrap::Call(pawn, trace)) return;
    ue_wrap::ParamFrame toss(R::FindDispatchFunctionCached(R::ClassOf(pawn), L"throwShit"));
    if (toss.Set(L"InputPin", body) && toss.Set(L"newVel", trace.Get<FVector>(L"velocity_fromCamera")))
        ue_wrap::Call(pawn, toss);
}

void StopHold(Hold& h, bool throwing = false) {
    void* const actor = h.actor.Get();
    void* const pawn = h.puppet.Get();
    if (actor && pawn && E::IsMainPlayerGrabbing(pawn, actor)) {
        if (throwing) Throw(pawn, actor);
        ue_wrap::ParamFrame drop(R::FindDispatchFunctionCached(R::ClassOf(pawn), L"dropGrabObject"));
        if (!ue_wrap::Call(pawn, drop))
            UE_LOGE("laptop_parts: could not release equipment from its native handle");
    }
    h.puppet.Reset();
    h.actor.Reset();
    h.part = kFree;
}

void UpdateHolds(net::Session& s) {
    for (uint8_t slot = 1; slot < net::kMaxPeers; ++slot) {
        auto& h = g_holds[slot];
        if (h.part == kFree) continue;
        auto* const remote = LivePuppet(s, slot);
        void* const pawn = h.puppet.Get();
        void* const actor = h.actor.Get();
        void* const handle = pawn ? E::ReadMainPlayerGrabHandle(pawn) : nullptr;
        if (!remote || !pawn || remote->GetActor() != pawn || !actor || !handle ||
            !E::IsMainPlayerGrabbing(pawn, actor) ||
            E::ReadPhysicsHandleGrabbedComponent(handle) != E::RootComponentOf(actor)) {
            StopHold(h);
            Answer(s, slot, h.request, false);
            continue;
        }
        FVector eye{};
        if (!E::ReadMainPlayerCameraLocation(pawn, eye)) continue;
        const auto aim = remote->GetSyncedAimDirection();
        const FVector target{eye.X + aim.X*h.depth, eye.Y + aim.Y*h.depth, eye.Z + aim.Z*h.depth};
        const Quat q = Compose(ToQuat(remote->GetSyncedAimRotation()), h.inView);
        E::SetPhysicsHandleTarget(handle, target, E::QuatToRotator(q.x, q.y, q.z, q.w));
    }
}

// The host's native pickup and the remote handles use the same bodies. Refuse its local
// pickup before the second handle can attach to one already in a remote player's hand.
sg::Verdict GuardHostPickup(const sg::Call& call) {
    if (!g_hostReady || call.object != players::Registry::Get().Local() || !call.locals) return sg::Verdict::Run;
    const auto off = R::FindParamOffset(call.function, L"hitResult");
    void* const component = off >= 0 ? ue_wrap::hit_result::Component(call.locals + off) : nullptr;
    if (component) {
        for (const auto& h : g_holds)
            if (void* actor = h.actor.Get(); actor && E::RootComponentOf(actor) == component) return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

uint8_t AimedPart(void* player) {
    E::MainPlayerGrabState grab{};
    if (trash_channel::ClientCarryEid() != element::kInvalidId ||
        !E::ReadMainPlayerGrabState(player, grab) || grab.grabbingActor || grab.holdingActor) return kFree;
    return PartOf(E::ReadMainPlayerHitActor(player));
}

bool SendClientAction(net::Session& s, uint8_t part, Action action) {
    uint16_t request = g_request;
    if (action == Action::Grab && ++request == 0) ++request;
    const net::LaptopEquipmentIntentPayload p{request, part, action};
    if (!s.SendReliable(net::ReliableKind::LaptopEquipmentIntent, &p, sizeof(p))) return false;
    g_request = request;
    g_pending = action == Action::Grab;
    g_wanted = g_pending ? part : kFree;
    g_confirmed = kFree;
    return true;
}

}  // namespace

void Tick(net::Session& s) {
    if (Disabled()) return;
    if (s.role() == net::Role::Client) {
        if (g_haveState && ApplyState(g_pendingState)) {
            if (!g_appliedState)
                UE_LOGI("laptop_parts: applied initial equipment layout %016llx", LayoutDigest(g_pendingState));
            g_appliedState = true;
            g_haveState = false;
            g_lastApplied = g_pendingState;
            coop::dev::laptop_part_drill::OnLayoutApplied(g_pendingState);
        } else if (g_appliedState && NowMs() >= g_nextParkCheck) {
            g_nextParkCheck = NowMs() + kParkCheckMs;
            if (AnyCopySimulating() && ApplyState(g_lastApplied) && ++g_reparked == 1)
                UE_LOGW("laptop_parts: a copy of the equipment was simulating here -- parked at the host's last layout");
        }
        // A hold the client still has when it enters an interface is let go: its press went to the interface.
        if (g_pending || g_confirmed != kFree) {
            void* const me = players::Registry::Get().Local();
            if (me && ue_wrap::device_screen::ReadActiveInterface(me))
                SendClientAction(s, g_pending ? g_wanted : g_confirmed, Action::Release);
        }
        return;
    }
    if (s.role() != net::Role::Host) return;
    g_refusals.Flush(net::RefusalTally::Clock::now());
    static const bool cableBindOff = config::ResolveFlag(config_registry::rows::laptop_cable_bind_off);
    if (!g_hostReady) {
        static bool watching = false;
        static uint64_t nextTry = 0;
        if (!watching && NowMs() >= nextTry) {
            nextTry = NowMs() + kWatchRetryMs;
            watching = sg::WatchName(kPickup, 0x4c504301, &GuardHostPickup, nullptr);
        }
        if (!watching) return NoteNotReady("the pickupObject watch was refused");
        if (!sg::NameWatchLive(kPickup, 0x4c504301)) return NoteNotReady("the pickupObject watch is not live");
        if (!cableBindOff && !L::BindEquipmentCables()) return NoteNotReady("the equipment cables did not bind");
        g_hostReady = true;
    }
    UpdateHolds(s);
    const uint64_t now = NowMs();
    if (now < g_nextSample || !s.AnyWorldReadyPeer()) return;
    g_nextSample = now + kSampleMs;
    net::LaptopEquipmentStatePayload state{};
    if (!ReadState(state)) return;
    for (int slot = 1; slot < net::kMaxPeers; ++slot)
        if (s.IsSlotWorldReady(slot)) PublishLayout(s, slot, state);
}

void SendJoinState(net::Session& s, int slot) {
    if (Disabled() || !g_hostReady || slot <= 0 || slot >= net::kMaxPeers) return;
    net::LaptopEquipmentStatePayload state{};
    if (ReadState(state)) PublishLayout(s, slot, state);
}

void OnState(const net::LaptopEquipmentStatePayload& state) {
    if (Disabled()) return;
    for (const auto& part : state.parts)
        if (!ValidPose(part)) return;
    g_pendingState = state;
    g_haveState = true;
}

void OnIntent(net::Session& s, uint8_t slot, const net::LaptopEquipmentIntentPayload& p) {
    if (Disabled() || !s.IsSlotWorldReady(slot) || p.part >= kCount || p.request == 0) return;
    auto& hold = g_holds[slot];
    switch (p.action) {
    case Action::Grab: {
        const char* why = "grab budget exhausted";
        if (hold.budget.Take(kGrabBudget, NowMs()))
            why = g_hostReady ? RefusalToStartHold(s, slot, hold, p.part) : "the equipment is loading";
        if (why) g_refusals.Note(slot, why, net::RefusalTally::Clock::now());
        else hold.request = p.request;
        Answer(s, slot, p.request, !why);
        break;
    }
    case Action::Release:
    case Action::Throw:
        if (hold.part != p.part || hold.request != p.request) return;
        StopHold(hold, p.action == Action::Throw);
        Answer(s, slot, p.request, false);
        UE_LOGI("laptop_parts: host released part %u for slot %u", p.part, slot);
        break;
    }
}

void OnAnswer(const net::LaptopEquipmentAnswerPayload& p) {
    if (p.request != g_request || p.held > 1) return;
    g_confirmed = p.held && g_pending ? g_wanted : kFree;
    g_pending = false;
    g_wanted = kFree;
}

bool WantsClientUse(void* player) {
    return !Disabled() && g_appliedState && !ue_wrap::device_screen::ReadActiveInterface(player) &&
           (g_confirmed != kFree || g_pending || AimedPart(player) != kFree);
}

bool ClientUse(net::Session& s, void* player) {
    if (Disabled() || !g_appliedState || ue_wrap::device_screen::ReadActiveInterface(player)) return false;
    if (g_pending || g_confirmed != kFree) {
        SendClientAction(s, g_pending ? g_wanted : g_confirmed, Action::Release);
        return true;
    }
    const uint8_t part = AimedPart(player);
    if (part == kFree) return false;
    SendClientAction(s, part, Action::Grab);
    return true;
}

bool ClientThrow(net::Session& s) {
    if (!g_pending && g_confirmed == kFree) return false;
    SendClientAction(s, g_pending ? g_wanted : g_confirmed, Action::Throw);
    return true;
}

bool ClientHasRequestedHold() { return g_pending || g_confirmed != kFree; }

bool ClientHasLayout() { return g_appliedState; }

bool ClientUseTraceHitsPart(uint8_t slot, uint8_t part) {
    auto* remote = players::Registry::Get().Puppet(slot);
    void* actor = Part(part);
    FVector eye{};
    if (!remote || !remote->valid() || !remote->HasPose() || !actor ||
        !E::ReadMainPlayerCameraLocation(remote->GetActor(), eye)) return false;
    const auto pickup = ue_wrap::facts::Resolve(kPickup);
    ue_wrap::ParamFrame params(pickup.Fn());
    return WritePickupHit(*remote, eye, actor, params);
}

int HolderOf(void* actor) {
    const uint8_t part = PartOf(actor);
    if (part == kFree) return -1;
    const uint8_t holder = g_hostReady ? HostHolder(actor) : g_mirrors[part].holder;
    return holder == kFree ? -1 : static_cast<int>(holder);
}

void OnDisconnect() {
    L::EndEquipmentCableDrive();
    g_refusals.Clear();
    for (auto& h : g_holds) StopHold(h);
    g_holds = {};
    for (auto& mirror : g_mirrors) {
        if (void* body = mirror.body.Get(); body && mirror.simulated) E::SetComponentSimulatePhysics(body, true);
        mirror = {};
    }
    g_published = {};
    g_hostReady = g_haveState = g_appliedState = g_pending = false;
    g_notReadySince = 0;
    g_notReadySaid = false;
    g_lastApplied = {};
    g_nextParkCheck = 0;
    g_reparked = 0;
    g_confirmed = g_wanted = kFree;
    g_request = 0;
    g_nextSample = 0;
}

void OnPeerLeft(int slot) {
    if (slot <= 0 || slot >= net::kMaxPeers) return;
    StopHold(g_holds[slot]);
    g_holds[slot] = {};
    g_published[slot] = {};
}

}  // namespace coop::laptop_parts
