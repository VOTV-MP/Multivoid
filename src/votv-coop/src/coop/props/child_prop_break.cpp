// coop/props/child_prop_break.cpp -- see coop/props/child_prop_break.h.

#include "coop/props/child_prop_break.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/portable_identity.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hit_judge.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace coop::child_prop_break {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowBroken, "child_prop_break", nullptr, L"broken", AnyClass);
UE_FACT_FN(kRowFire, "child_prop_break", L"comp_physicsImpact_C", L"fireDamage", Declared);
constexpr int kTag = 0x43504231;  // 'CPB1'

// A swing's rate and queue, as the hit intent's own (coop/player/hit_intent).
constexpr N::IntentBudget kBudget{4.0f, 2.0f};
constexpr size_t kMaxPending = 8;
constexpr size_t kMaxName = sizeof(N::WireKey::data);

enum class Why : uint8_t { QueueFull, NotReady, NoEye, NoProp, NotRun };
const char* Text(Why w) {
    switch (w) {
    case Why::QueueFull: return "queue full";
    case Why::NotReady:  return "slot not world-ready";
    case Why::NoEye:     return "no eye";
    case Why::NoProp:    return "no such child prop here";
    case Why::NotRun:    return "addDamage did not run";
    }
    return "?";
}

struct Queued {
    N::ChildPropHitAskPayload req{};
    FVector eye{};
    FVector aim{};
    bool haveEye = false;
};
struct Slot {
    N::IntentQueue<Queued> queue;
};

N::Session* g_session = nullptr;
bool g_installed = false;
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"child_prop_break"};
uint32_t g_refused = 0, g_applied = 0;
const char* g_lastRefusal = "";  // [dev] the newest refusal's reason, a static string
std::vector<std::pair<std::wstring, std::wstring>> g_broken;  // this world's, class and portable key; a client keeps none

// [dev] The drill's red: a break is told to no one and a client's swing is asked of no one, as before this lane.
bool Off() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::child_prop_break_off);
    return s;
}
bool Is(N::Role role) { return !Off() && g_session && g_session->running() && g_session->role() == role; }

// A break is remembered here unless this machine is a client: a world hosted after a door broke owes its joiners that too.
bool Keeps() { return !Off() && !(g_session && g_session->running() && g_session->role() == N::Role::Client); }

void Refuse(int slot, const char* why) {
    ++g_refused;
    g_lastRefusal = why;
    g_tally.Note(static_cast<uint8_t>(slot), why, N::RefusalTally::Clock::now());
}

// The classes whose child prop had a name the wire cannot carry, each said once.
std::vector<std::wstring> g_unnamed;

// A live child-actor prop's class and portable key; false when it is none, or has a name the wire cannot carry.
bool Named(void* o, std::wstring& cls, std::wstring& key) {
    if (!o || !R::IsLive(o) || !E::IsChildActor(o) || !ue_wrap::prop::IsDescendantOfProp(o)) return false;
    key = coop::element::PortableWireKey(o);
    cls = R::ClassNameOf(o);
    if (!key.empty() && !cls.empty() && cls.size() <= kMaxName) return true;
    if (std::find(g_unnamed.begin(), g_unnamed.end(), cls) == g_unnamed.end()) {
        g_unnamed.push_back(cls);
        UE_LOGW("child_prop_break: a building's %ls cannot be named on the wire (key '%ls') -- neither its break nor a "
                "swing at it is carried", cls.c_str(), key.c_str());
    }
    return false;
}

// The live child prop of that class and key, or null: a walk of the class's actors, once per break or served swing.
void* Find(const std::wstring& cls, const std::wstring& key) {
    for (void* o : R::FindObjectsByClass(cls.c_str()))
        if (o && R::IsLive(o) && E::IsChildActor(o) && ue_wrap::prop::IsDescendantOfProp(o) &&
            coop::element::PortableWireKey(o) == key)
            return o;
    return nullptr;
}

N::ChildPropBreakPayload Row(const std::wstring& cls, const std::wstring& key) {
    N::ChildPropBreakPayload p{};
    N::WireKeyFromString(cls, p.cls);
    N::WireKeyFromString(key, p.key);
    return p;
}

void Broke(const std::wstring& cls, const std::wstring& key) {
    g_broken.emplace_back(cls, key);
    if (!Is(N::Role::Host)) return;
    const N::ChildPropBreakPayload p = Row(cls, key);
    g_session->SendReliable(N::ReliableKind::ChildPropBreak, &p, sizeof(p));
    UE_LOGI("child_prop_break: %ls %ls broke -- every client is told", cls.c_str(), key.c_str());
}

void OnBrokenPost(const SG::Call& c) {
    std::wstring cls, key;
    if (Keeps() && Named(c.object, cls, key)) Broke(cls, key);
}

// fireDamage destroys its owner within the call, and the parent chain a portable key reads goes with it: the owner is named
// at the entry, and told at the exit when it is gone. Calls can nest (a burning prop's break may burn a neighbour), so the
// entries stack. A call another watch cancels has no exit: an exit takes its own component's entry and drops those above.
struct Burning {
    void* comp = nullptr;
    void* owner = nullptr;
    int32_t ownerIdx = -1;
    std::wstring cls, key;
};
constexpr size_t kMaxBurning = 4;
std::vector<Burning> g_burning;  // innermost last

SG::Verdict OnFirePre(const SG::Call& c) {
    Burning b;
    b.comp = c.object;
    b.owner = c.object && Keeps() ? R::OuterOf(c.object) : nullptr;
    if (!Named(b.owner, b.cls, b.key)) return SG::Verdict::Run;
    b.ownerIdx = R::InternalIndexOf(b.owner);
    if (g_burning.size() >= kMaxBurning) g_burning.erase(g_burning.begin());
    g_burning.push_back(std::move(b));
    return SG::Verdict::Run;
}
void OnFirePost(const SG::Call& c) {
    for (size_t i = g_burning.size(); i-- > 0;) {
        if (g_burning[i].comp != c.object) continue;
        const Burning b = std::move(g_burning[i]);
        g_burning.resize(i);
        if (!R::IsLiveByIndex(b.owner, b.ownerIdx)) Broke(b.cls, b.key);
        return;
    }
}

// A world's load builds its doors again.
void OnWorldChange() noexcept {
    g_broken.clear();
    g_burning.clear();
}

// One swing, judged against the eye and aim of its arrival.
void Serve(int slot, const Queued& q) {
    if (!g_session->IsSlotWorldReady(slot)) return Refuse(slot, Text(Why::NotReady));
    if (!q.haveEye) return Refuse(slot, Text(Why::NoEye));
    // The class is the sender's word, and Find reads every instance of it: the judge's tests that need no target come first.
    ue_wrap::weapon_catalog::Swing swing;
    const char* why = nullptr;
    if (!coop::hit_judge::SwingReady(slot, swing, why)) return Refuse(slot, why);
    const std::wstring cls = N::StringFromWireKey(q.req.cls), key = N::StringFromWireKey(q.req.key);
    void* const prop = Find(cls, key);
    if (!prop) return Refuse(slot, Text(Why::NoProp));
    const FVector hit{q.req.hitLoc[0], q.req.hitLoc[1], q.req.hitLoc[2]};
    float damage = 0.f;
    // The prop must be the first thing the swing's replayed line meets: a point merely near it could be named through a wall.
    if (!coop::hit_judge::JudgeHit(slot, q.eye, q.aim, hit, prop, &coop::hit_judge::OnPiece, q.req.damage, damage, why))
        return Refuse(slot, why);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop), L"addDamage"));
    if (!f.valid() || !f.Set<float>(L"damage", damage) || !ue_wrap::Call(prop, f)) return Refuse(slot, Text(Why::NotRun));
    if (++g_applied == 1)
        UE_LOGI("child_prop_break: slot %d's swing at %ls %ls landed for %.1f (the first; the rest are counted)", slot,
                cls.c_str(), key.c_str(), damage);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    const bool broken = SG::WatchName(kRowBroken, kTag, nullptr, &OnBrokenPost);
    const bool fire = SG::WatchName(kRowFire, kTag, &OnFirePre, &OnFirePost);
    g_installed = true;
    if (!ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange))
        UE_LOGE("child_prop_break: no world-change listener -- a joiner is told of doors broken in an earlier world");
    if (!broken || !fire)
        UE_LOGE("child_prop_break: a watch did not register (broken=%d fire=%d) -- that break leaves the prop on the clients",
                broken ? 1 : 0, fire ? 1 : 0);
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const Queued& q) {
            Serve(slot, q);
            return N::Served::Done;
        });
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

bool AskHit(void* prop, float damage, const FVector& hitLoc) {
    std::wstring cls, key;
    if (!Is(N::Role::Client) || !Named(prop, cls, key)) return false;
    N::ChildPropHitAskPayload p{};
    N::WireKeyFromString(cls, p.cls);
    N::WireKeyFromString(key, p.key);
    p.damage = damage;
    p.hitLoc[0] = hitLoc.X;
    p.hitLoc[1] = hitLoc.Y;
    p.hitLoc[2] = hitLoc.Z;
    return g_session->SendReliable(N::ReliableKind::ChildPropHitAsk, &p, sizeof(p));
}

void OnHitAsk(int senderSlot, const N::ChildPropHitAskPayload& p) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    Slot& sl = g_slots[senderSlot];
    // A full queue refuses before the eye is read, as the hit intent's does.
    if (sl.queue.size() >= kMaxPending) return Refuse(senderSlot, Text(Why::QueueFull));
    Queued q;
    q.req = p;
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(static_cast<uint8_t>(senderSlot));
    q.haveEye = rp.valid() && rp.HasPose() && rp.TryGetEyePosition(q.eye);
    if (q.haveEye) q.aim = rp.GetLatestAimDirection();
    sl.queue.Push(std::move(q), kMaxPending);
}

void OnBreak(const N::ChildPropBreakPayload& p) {
    if (!Is(N::Role::Client)) return;
    const std::wstring cls = N::StringFromWireKey(p.cls), key = N::StringFromWireKey(p.key);
    void* const o = Find(cls, key);
    if (o) E::DestroyActor(o);
    // None here is ordinary: a break told while this world loaded is told again at its world-ready.
    UE_LOGI("child_prop_break: the host broke %ls %ls -- %s", cls.c_str(), key.c_str(), o ? "gone here too" : "none here");
}

void OnPeerWorldReady(uint8_t slot) {
    if (!Is(N::Role::Host) || g_broken.empty()) return;
    for (const auto& b : g_broken) {
        const N::ChildPropBreakPayload p = Row(b.first, b.second);
        g_session->SendReliableToSlot(slot, N::ReliableKind::ChildPropBreak, &p, sizeof(p));
    }
    UE_LOGI("child_prop_break: slot %u told of the %zu broken in this world", static_cast<unsigned>(slot), g_broken.size());
}

void OnDisconnect() {
    g_tally.Clear();
}

uint32_t DevRefused() { return g_refused; }
uint32_t DevApplied() { return g_applied; }
const char* DevLastRefusal() { return g_lastRefusal; }
void DevForget() { g_broken.clear(); }

}  // namespace coop::child_prop_break
