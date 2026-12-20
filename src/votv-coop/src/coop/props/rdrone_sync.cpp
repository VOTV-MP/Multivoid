// coop/props/rdrone_sync.cpp -- see coop/props/rdrone_sync.h.
//
// prop_rdrone_C's graph (0.9.0n): actionOptionIndex checks action == 8 to toggle `active` and calls
// `upd` (sets `look` yaw, `lgh` glow template, `Audio`, `bladesSpin`/`blades` visibility and
// damping). ReceiveTick runs hover/stabilization forces and torque while `active`, drains `energy`
// (0..100) by dt/9, turns `active` off when `energy < 0`, and recharges `energy` by dt/6 while
// `charging` (cordPlugged/cordUnplugged). ui_laptop_C::moveRC drives flight via `move(forward, rot,
// up)` with droneMultiply = (5000, 150, 5000) scaled by 0.25 or 1.25 (shift); `alight` sets
// `lightActive`.

#include "coop/props/rdrone_sync.h"

#include "coop/element/registry.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace coop::rdrone_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace DO = coop::device_occupancy;
namespace N  = coop::net;

UE_FACT_FN(kRowTick,   "rdrone_sync", L"prop_rdrone_C", L"ReceiveTick",       Declared);
UE_FACT_FN(kRowAction, "rdrone_sync", L"prop_rdrone_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowMove,   "rdrone_sync", L"prop_rdrone_C", L"move",              Declared);
UE_FACT_FN(kRowAlight, "rdrone_sync", L"prop_rdrone_C", L"alight",            Declared);
UE_FACT_FN(kRowUpd,    "rdrone_sync", L"prop_rdrone_C", L"upd",               Declared);
constexpr int kTagTick   = 0x52445201;  // 'RDR' 1..5
constexpr int kTagAction = 0x52445202;
constexpr int kTagMove   = 0x52445203;
constexpr int kTagAlight = 0x52445204;
constexpr int kTagUpd    = 0x52445205;

constexpr uint8_t  kActionSwitch       = 8;      // EInteractionActions: recon drone power toggle
constexpr uint8_t  kFlagActive         = 0x01;
constexpr uint8_t  kFlagCharging       = 0x02;
constexpr uint8_t  kFlagLight          = 0x04;
constexpr uint8_t  kOpToggleActive     = 0;
constexpr uint8_t  kOpSetLight         = 1;
constexpr float    kReachCm            = 600.f;  // power switch reach from player eye to drone
constexpr float    kEnergyStep         = 1.0f;   // publish energy when it moves at least 1%
constexpr uint64_t kIntentEveryMs      = 250;
constexpr uint64_t kControlSendMs      = 50;     // 20 Hz steady-state client pilot feed
constexpr uint64_t kControlTimeoutMs   = 250;    // stop applying remote input after silence
constexpr uint64_t kEnergyPollMs       = 1000;
constexpr size_t   kMaxHeld            = 64;
constexpr size_t   kMaxIntents         = 64;
constexpr wchar_t  kLaptopClaim[]      = L"laptop";
constexpr N::IntentBudget kControlBudget{16.f, 30.f};

coop::net::Session* g_session = nullptr;
bool g_watched = false;

bool IsHost()   { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool ReadBool(void* obj, const wchar_t* name, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return false;
    out = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    return true;
}

void WriteBool(void* obj, const wchar_t* name, bool val) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return;
    uint8_t& b = *(static_cast<uint8_t*>(obj) + off);
    b = val ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

bool ReadEnergy(void* drone, float& out) {
    const int32_t off = drone ? R::FindPropertyOffset(R::ClassOf(drone), L"energy") : -1;
    if (off < 0) return false;
    float v = 0.f;
    std::memcpy(&v, static_cast<const char*>(drone) + off, sizeof(v));
    if (!std::isfinite(v)) return false;
    out = v < 0.f ? 0.f : (v > 100.f ? 100.f : v);
    return true;
}

void WriteEnergy(void* drone, float val) {
    const int32_t off = drone ? R::FindPropertyOffset(R::ClassOf(drone), L"energy") : -1;
    if (off < 0) return;
    std::memcpy(static_cast<char*>(drone) + off, &val, sizeof(val));
}

bool ReadSnapshot(void* drone, uint8_t& flags, float& energy) {
    bool active = false, charging = false, light = false;
    if (!ReadBool(drone, L"active", active)) return false;
    ReadBool(drone, L"charging", charging);
    ReadBool(drone, L"lightActive", light);
    if (!ReadEnergy(drone, energy)) energy = 0.f;
    flags = (active ? kFlagActive : 0) | (charging ? kFlagCharging : 0) | (light ? kFlagLight : 0);
    return true;
}

uint32_t EidOf(void* drone) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(drone);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool IsLiveDrone(void* obj) { return obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"); }

bool IsDroneOf(void* cls, void* base) {
    return base && R::IsDescendantOfAny(cls, &base, 1, 16);
}

bool IsDroneClass(void* cls) { return IsDroneOf(cls, OI::ClassByName(L"prop_rdrone_C")); }

template <class F>
void ForEachDrone(F&& fn) {
    struct Walk { void* base; std::vector<void*> classes; } walk{OI::ClassByName(L"prop_rdrone_C"), {}};
    OI::ForEachClass([](void* ctx, void* cls, void*) {
        Walk& w = *static_cast<Walk*>(ctx);
        if (IsDroneOf(cls, w.base)) w.classes.push_back(cls);
    }, &walk);
    std::vector<void*> found;
    for (void* cls : walk.classes)
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (IsLiveDrone(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &found);
    for (void* d : found) fn(d);
}

// ---- host --------------------------------------------------------------------------------------------------------
struct Known {
    ue_wrap::CachedObjRef ref;
    uint8_t  flags = 0;
    float    energy = 0.f;
    uint64_t lastEnergyMs = 0;
    bool     claimed = false;
};
std::vector<Known> g_known;

struct QueuedIntent { int slot; N::RdroneIntentPayload p; };
std::vector<QueuedIntent> g_intents;
uint64_t g_lastIntentMs[N::kMaxPeers] = {};

struct RemoteControl {
    int      slot = 0;
    uint32_t eid = 0;
    float    forward = 0.f;
    float    rot = 0.f;
    float    up = 0.f;
    uint64_t lastRecvMs = 0;
};
std::vector<RemoteControl> g_remoteControls;
coop::roster_ledger::PerSlotState<N::IntentBucket> g_controlBuckets;

bool SendState(void* drone, uint8_t flags, float energy, int slot) {
    if (!g_session) return false;
    N::RdroneStatePayload p{};
    p.eid    = EidOf(drone);
    p.flags  = flags;
    p.energy = energy;
    if (!p.eid) return false;
    return slot >= 0
        ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::RdroneState, &p, sizeof(p))
        : g_session->SendReliable(N::ReliableKind::RdroneState, &p, sizeof(p));
}

bool PressSwitch(void* drone) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(drone), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"action", kActionSwitch);
    return ue_wrap::Call(drone, f);
}

bool CallAlight(void* drone, bool on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(drone), L"alight"));
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"lightActive", on ? 1 : 0);
    return ue_wrap::Call(drone, f);
}

bool CallMove(void* drone, float forward, float rot, float up) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(drone), L"move"));
    if (!f.valid()) return false;
    f.Set<float>(L"forward", forward);
    f.Set<float>(L"rot", rot);
    f.Set<float>(L"up", up);
    return ue_wrap::Call(drone, f);
}

Known* FindKnown(void* drone) {
    for (Known& k : g_known)
        if (k.ref.Is(drone)) return &k;
    return nullptr;
}

// While active, the host claims the drone on prop_drive_host so every peer mirrors its flight; when
// switched off, releasing lets it coast down to rest under gravity.
void SyncDrive(void* drone, bool active, Known& k) {
    if (active) {
        if (!coop::prop_drive_host::InAHand(drone)) {
            coop::prop_drive_host::Claim(drone, "rdrone");
            k.claimed = true;
        }
    } else if (k.claimed) {
        coop::prop_drive_host::Release(drone);
        k.claimed = false;
    }
}

void Announce(void* drone) {
    uint8_t flags = 0;
    float energy = 0.f;
    if (!IsHost() || !ReadSnapshot(drone, flags, energy)) return;
    Known* k = FindKnown(drone);
    if (!k) {
        for (size_t i = 0; i < g_known.size();)
            if (!g_known[i].ref.Alive()) g_known.erase(g_known.begin() + static_cast<std::ptrdiff_t>(i));
            else ++i;
        g_known.emplace_back();
        g_known.back().ref.Set(drone);
        k = &g_known.back();
    }
    k->flags = flags;
    k->energy = energy;
    k->lastEnergyMs = NowMs();
    if (g_session->connected()) SendState(drone, flags, energy, -1);
    SyncDrive(drone, (flags & kFlagActive) != 0, *k);
}

void JudgeIntents() {
    if (g_intents.empty()) return;
    std::vector<QueuedIntent> intents;
    intents.swap(g_intents);
    std::vector<QueuedIntent> held;
    for (const QueuedIntent& qi : intents) {
        if (!g_session->IsSlotConnected(qi.slot)) continue;
        void* const drone = EL::LiveActorOfType(static_cast<EL::ElementId>(qi.p.eid), EL::ElementType::Prop);
        uint8_t flags = 0;
        float energy = 0.f;
        if (!drone || !IsDroneClass(R::ClassOf(drone)) || !ReadSnapshot(drone, flags, energy)) {
            UE_LOGW("rdrone_sync: HOST slot %d intent for unknown drone eid %u -- refused", qi.slot, qi.p.eid);
            continue;
        }
        if (qi.p.op == kOpToggleActive) {
            coop::RemotePlayer& rp = coop::puppet_drive::Puppet(static_cast<uint8_t>(qi.slot));
            ue_wrap::FVector eye{}, at{};
            if (!rp.valid() || !rp.TryGetEyePosition(eye)) {
                held.push_back(qi);
                continue;
            }
            if (!E::TryGetActorLocation(drone, at)) continue;
            const float dx = eye.X - at.X, dy = eye.Y - at.Y, dz = eye.Z - at.Z;
            if (dx * dx + dy * dy + dz * dz > kReachCm * kReachCm) {
                UE_LOGW("rdrone_sync: HOST slot %d toggled drone eid %u from out of reach -- refused", qi.slot, qi.p.eid);
                SendState(drone, flags, energy, qi.slot);
                continue;
            }
            const bool active = (flags & kFlagActive) != 0;
            if (active == (qi.p.value != 0)) {
                SendState(drone, flags, energy, qi.slot);
                continue;
            }
            const bool ran = PressSwitch(drone);
            UE_LOGI("rdrone_sync: HOST slot %d switched drone eid %u %hs (ran=%d)",
                    qi.slot, qi.p.eid, qi.p.value ? "on" : "off", ran ? 1 : 0);
        } else if (qi.p.op == kOpSetLight) {
            if (DO::HolderOf(kLaptopClaim) != static_cast<uint8_t>(qi.slot)) {
                SendState(drone, flags, energy, qi.slot);
                continue;
            }
            const bool light = (flags & kFlagLight) != 0;
            if (light == (qi.p.value != 0)) {
                SendState(drone, flags, energy, qi.slot);
                continue;
            }
            CallAlight(drone, qi.p.value != 0);
        }
    }
    if (!held.empty()) g_intents.insert(g_intents.begin(), held.begin(), held.end());
}

void DriveRemoteControls() {
    if (g_remoteControls.empty()) return;
    const uint64_t now = NowMs();
    for (size_t i = 0; i < g_remoteControls.size();) {
        const RemoteControl& rc = g_remoteControls[i];
        const bool expired = !g_session->IsSlotConnected(rc.slot) ||
                             !g_session->IsSlotReady(rc.slot) ||
                             DO::HolderOf(kLaptopClaim) != static_cast<uint8_t>(rc.slot) ||
                             now - rc.lastRecvMs > kControlTimeoutMs;
        if (expired) {
            g_remoteControls.erase(g_remoteControls.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        void* const drone = EL::LiveActorOfType(static_cast<EL::ElementId>(rc.eid), EL::ElementType::Prop);
        uint8_t flags = 0;
        float energy = 0.f;
        if (!drone || !IsDroneClass(R::ClassOf(drone)) || !ReadSnapshot(drone, flags, energy) ||
            !(flags & kFlagActive) || energy <= 0.f) {
            g_remoteControls.erase(g_remoteControls.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        CallMove(drone, rc.forward, rc.rot, rc.up);
        ++i;
    }
}

void PumpKnown() {
    const uint64_t now = NowMs();
    for (size_t i = 0; i < g_known.size();) {
        if (!g_known[i].ref.Alive()) {
            g_known.erase(g_known.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        Known& k = g_known[i++];
        void* const drone = k.ref.Get();
        uint8_t flags = 0;
        float energy = 0.f;
        if (!drone || !ReadSnapshot(drone, flags, energy)) continue;
        const bool active = (flags & kFlagActive) != 0;
        if (active) SyncDrive(drone, true, k);
        const bool flagsChanged = flags != k.flags;
        const bool energyDue = ((flags & (kFlagActive | kFlagCharging)) != 0 &&
                                now - k.lastEnergyMs >= kEnergyPollMs &&
                                std::fabs(energy - k.energy) >= kEnergyStep) ||
                               (energy <= 0.f && k.energy > 0.f);
        if (flagsChanged || energyDue) {
            k.flags = flags;
            k.energy = energy;
            k.lastEnergyMs = now;
            if (g_session->connected()) SendState(drone, flags, energy, -1);
            if (flagsChanged) SyncDrive(drone, active, k);
        }
    }
}

// ---- birth enrol seam (any thread) -------------------------------------------------------------------------------
constexpr size_t kBornCap = 16;
struct Born { void* actor; EL::ElementId eid; };
std::mutex g_bornMutex;
Born g_born[kBornCap];
size_t g_bornCount = 0;
std::atomic<size_t> g_bornPending{0};
std::atomic<bool> g_bornFullSaid{false};
std::atomic<void*> g_droneClass{nullptr};

void RefreshClass() {
    static uint64_t s_set = ~0ull, s_unlist = ~0ull;
    const uint64_t set = OI::ClassSetVersion(), unlist = OI::ClassUnlistVersion();
    if (set == s_set && unlist == s_unlist) return;
    s_set = set;
    s_unlist = unlist;
    g_droneClass.store(OI::ClassByName(L"prop_rdrone_C"), std::memory_order_release);
}

void OnExpressed(void* actor, EL::ElementId eid) {
    void* const cls = g_droneClass.load(std::memory_order_acquire);
    if (!actor || !IsDroneOf(R::ClassOf(actor), cls)) return;
    bool full = false;
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        if (g_bornCount >= kBornCap) {
            full = true;
        } else {
            g_born[g_bornCount++] = Born{actor, eid};
            g_bornPending.store(g_bornCount, std::memory_order_release);
        }
    }
    if (full && !g_bornFullSaid.exchange(true))
        UE_LOGW("rdrone_sync: birth queue full (%zu); a drone is announced at the next joiner", kBornCap);
}

void DrainBorn() {
    if (g_bornPending.load(std::memory_order_acquire) == 0) return;
    Born taken[kBornCap];
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        for (; n < g_bornCount; ++n) taken[n] = g_born[n];
        g_bornCount = 0;
        g_bornPending.store(0, std::memory_order_release);
    }
    for (size_t i = 0; i < n; ++i)
        if (EL::Registry::Get().EidForActor(taken[i].actor) == taken[i].eid && R::IsLive(taken[i].actor))
            Announce(taken[i].actor);
}

void TickHost() {
    RefreshClass();
    DrainBorn();
    JudgeIntents();
    DriveRemoteControls();
    PumpKnown();
}

void OnHostStateMutationPost(const sg::Call& c) {
    if (!IsHost() || !c.object) return;
    Known* k = FindKnown(c.object);
    if (!k) {
        if (EidOf(c.object)) Announce(c.object);
        return;
    }
    uint8_t flags = 0;
    float energy = 0.f;
    if (!ReadSnapshot(c.object, flags, energy)) return;
    if (flags == k->flags) return;
    k->flags = flags;
    k->energy = energy;
    k->lastEnergyMs = NowMs();
    if (g_session->connected()) SendState(c.object, flags, energy, -1);
    SyncDrive(c.object, (flags & kFlagActive) != 0, *k);
}

// ---- client ------------------------------------------------------------------------------------------------------
std::vector<N::RdroneStatePayload> g_held;
bool g_heldFullSaid = false;

struct ClientControlState {
    uint32_t eid = 0;
    float    forward = 0.f;
    float    rot = 0.f;
    float    up = 0.f;
    uint64_t lastSendMs = 0;
    bool     active = false;
};
ClientControlState g_clientCtrl;

bool ApplyTo(void* drone, const N::RdroneStatePayload& p) {
    uint8_t curFlags = 0;
    float curEnergy = 0.f;
    if (!ReadSnapshot(drone, curFlags, curEnergy)) return false;
    WriteEnergy(drone, p.energy);
    WriteBool(drone, L"lightActive", (p.flags & kFlagLight) != 0);
    const uint8_t visMask = kFlagActive | kFlagCharging;
    if ((curFlags & visMask) != (p.flags & visMask)) {
        WriteBool(drone, L"active", (p.flags & kFlagActive) != 0);
        WriteBool(drone, L"charging", (p.flags & kFlagCharging) != 0);
        void* const upd = R::FindDispatchFunctionCached(R::ClassOf(drone), L"upd");
        const bool ran = upd && R::CallFunction(drone, upd, nullptr);
        UE_LOGI("rdrone_sync: CLIENT drone eid %u active=%d charging=%d (upd ran=%d)",
                p.eid, (p.flags & kFlagActive) ? 1 : 0, (p.flags & kFlagCharging) ? 1 : 0, ran ? 1 : 0);
    }
    return true;
}

// ---- script-body gate --------------------------------------------------------------------------------------------
// Parking: removes the client copy as a second flight/energy author; the host owns ReceiveTick and
// streams pose through prop_drive_host and state through RdroneState.
sg::Verdict OnTickPre(const sg::Call&) { return IsClient() ? sg::Verdict::Cancel : sg::Verdict::Run; }

sg::Verdict OnActionPre(const sg::Call& c) {
    if (!IsClient() || !c.object || !c.function || !c.locals) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"action");
    if (off < 0 || c.locals[off] != kActionSwitch) return sg::Verdict::Run;
    bool active = false;
    N::RdroneIntentPayload p{};
    p.eid = EidOf(c.object);
    if (!p.eid || !ReadBool(c.object, L"active", active)) return sg::Verdict::Cancel;
    const uint64_t now = NowMs();
    static uint64_t s_lastMs = 0;
    if (now - s_lastMs < kIntentEveryMs) return sg::Verdict::Cancel;
    s_lastMs = now;
    p.op = kOpToggleActive;
    p.value = active ? 0 : 1;
    g_session->SendReliable(N::ReliableKind::RdroneIntent, &p, sizeof(p));
    return sg::Verdict::Cancel;
}

sg::Verdict OnAlightPre(const sg::Call& c) {
    if (!IsClient() || !c.object || !c.function || !c.locals) return sg::Verdict::Run;
    const int32_t off = R::FindParamOffset(c.function, L"lightActive");
    if (off < 0) return sg::Verdict::Cancel;
    N::RdroneIntentPayload p{};
    p.eid = EidOf(c.object);
    if (!p.eid) return sg::Verdict::Cancel;
    p.op = kOpSetLight;
    p.value = c.locals[off] != 0 ? 1 : 0;
    g_session->SendReliable(N::ReliableKind::RdroneIntent, &p, sizeof(p));
    return sg::Verdict::Cancel;
}

sg::Verdict OnMovePre(const sg::Call& c) {
    if (!IsClient() || !c.object || !c.function || !c.locals) return sg::Verdict::Run;
    const uint32_t eid = EidOf(c.object);
    if (!eid || !DO::LocalHolds(kLaptopClaim)) return sg::Verdict::Cancel;
    const int32_t offF = R::FindParamOffset(c.function, L"forward");
    const int32_t offR = R::FindParamOffset(c.function, L"rot");
    const int32_t offU = R::FindParamOffset(c.function, L"up");
    if (offF < 0 || offR < 0 || offU < 0) return sg::Verdict::Cancel;
    float fwd = 0.f, rot = 0.f, up = 0.f;
    std::memcpy(&fwd, c.locals + offF, sizeof(fwd));
    std::memcpy(&rot, c.locals + offR, sizeof(rot));
    std::memcpy(&up,  c.locals + offU, sizeof(up));
    if (!std::isfinite(fwd) || !std::isfinite(rot) || !std::isfinite(up)) return sg::Verdict::Cancel;

    const bool nonZero = (fwd != 0.f || rot != 0.f || up != 0.f);
    if (!nonZero && (!g_clientCtrl.active || g_clientCtrl.eid != eid)) return sg::Verdict::Cancel;

    const uint64_t now = NowMs();
    const bool changed = !g_clientCtrl.active || g_clientCtrl.eid != eid ||
                         std::fabs(fwd - g_clientCtrl.forward) > 1e-2f ||
                         std::fabs(rot - g_clientCtrl.rot) > 1e-2f ||
                         std::fabs(up  - g_clientCtrl.up) > 1e-2f;
    if (!changed && now - g_clientCtrl.lastSendMs < kControlSendMs) return sg::Verdict::Cancel;

    N::RdroneControlPayload p{};
    p.eid = eid;
    p.forward = fwd;
    p.rot = rot;
    p.up = up;
    if (g_session->SendReliable(N::ReliableKind::RdroneControl, &p, sizeof(p))) {
        g_clientCtrl.eid = eid;
        g_clientCtrl.forward = fwd;
        g_clientCtrl.rot = rot;
        g_clientCtrl.up = up;
        g_clientCtrl.lastSendMs = now;
        g_clientCtrl.active = nonZero;
    }
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    const bool t = sg::WatchName(kRowTick,   kTagTick,   &OnTickPre,   nullptr);
    const bool a = sg::WatchName(kRowAction, kTagAction, &OnActionPre, nullptr);
    const bool m = sg::WatchName(kRowMove,   kTagMove,   &OnMovePre,   nullptr);
    const bool l = sg::WatchName(kRowAlight, kTagAlight, &OnAlightPre, &OnHostStateMutationPost);
    const bool u = sg::WatchName(kRowUpd,    kTagUpd,    nullptr,      &OnHostStateMutationPost);
    if (!t || !a || !m || !l || !u)
        UE_LOGE("rdrone_sync: a watch was refused (tick=%d action=%d move=%d alight=%d upd=%d)",
                t ? 1 : 0, a ? 1 : 0, m ? 1 : 0, l ? 1 : 0, u ? 1 : 0);
    else
        UE_LOGI("rdrone_sync: watches on prop_rdrone_C registered");
    if (!coop::prop_element_tracker::SubscribeHostPropExpressed(&OnExpressed))
        UE_LOGE("rdrone_sync: prop subscriber table full -- drones will not announce at birth");
}

void Tick() {
    if (IsHost()) TickHost();
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot < 0) return;
    ForEachDrone([slot](void* drone) {
        if (!FindKnown(drone)) {
            Announce(drone);
            return;
        }
        uint8_t flags = 0;
        float energy = 0.f;
        if (ReadSnapshot(drone, flags, energy)) SendState(drone, flags, energy, slot);
    });
}

void OnIntent(int senderSlot, const coop::net::RdroneIntentPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (g_intents.size() >= kMaxIntents) {
        UE_LOGW("rdrone_sync: HOST %zu intents waiting -- slot %d drone eid %u refused",
                kMaxIntents, senderSlot, p.eid);
        return;
    }
    const uint64_t now = NowMs();
    if (now - g_lastIntentMs[senderSlot] < kIntentEveryMs) return;
    g_lastIntentMs[senderSlot] = now;
    g_intents.push_back({senderSlot, p});
}

void OnControl(int senderSlot, const coop::net::RdroneControlPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (!g_session->IsSlotReady(senderSlot)) return;
    if (DO::HolderOf(kLaptopClaim) != static_cast<uint8_t>(senderSlot)) return;
    const uint64_t now = NowMs();
    if (!g_controlBuckets[senderSlot].Take(kControlBudget, now)) return;

    const bool nonZero = (p.forward != 0.f || p.rot != 0.f || p.up != 0.f);
    for (size_t i = 0; i < g_remoteControls.size(); ++i) {
        if (g_remoteControls[i].eid == p.eid) {
            if (!nonZero) {
                g_remoteControls.erase(g_remoteControls.begin() + static_cast<std::ptrdiff_t>(i));
                return;
            }
            g_remoteControls[i].slot = senderSlot;
            g_remoteControls[i].forward = p.forward;
            g_remoteControls[i].rot = p.rot;
            g_remoteControls[i].up = p.up;
            g_remoteControls[i].lastRecvMs = now;
            return;
        }
    }
    if (nonZero) {
        g_remoteControls.push_back({senderSlot, p.eid, p.forward, p.rot, p.up, now});
    }
}

void OnState(const coop::net::RdroneStatePayload& p) {
    if (!IsClient()) return;
    void* const drone = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (drone && ApplyTo(drone, p)) return;
    for (N::RdroneStatePayload& h : g_held)
        if (h.eid == p.eid) {
            h = p;
            return;
        }
    if (g_held.size() >= kMaxHeld) {
        if (!g_heldFullSaid) {
            g_heldFullSaid = true;
            UE_LOGW("rdrone_sync: CLIENT %zu drone states held -- eid %u dropped", kMaxHeld, p.eid);
        }
        return;
    }
    g_held.push_back(p);
}

void OnBound(uint32_t eid, void* actor, const wchar_t* cls) {
    if (!IsClient() || !actor || !cls || !IsDroneClass(R::ClassOf(actor))) return;
    for (size_t i = 0; i < g_held.size(); ++i) {
        if (g_held[i].eid != eid) continue;
        const N::RdroneStatePayload held = g_held[i];
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        ApplyTo(actor, held);
        break;
    }
}

void OnClientWorldReady() {
    g_held.clear();
    g_heldFullSaid = false;
    g_clientCtrl = ClientControlState{};
}

void OnDisconnect() {
    OnClientWorldReady();
    g_known.clear();
    g_intents.clear();
    g_remoteControls.clear();
    std::memset(g_lastIntentMs, 0, sizeof(g_lastIntentMs));
}

}  // namespace coop::rdrone_sync
