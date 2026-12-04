// coop/props/prop_act_state.cpp -- see coop/props/prop_act_state.h.

#include "coop/props/prop_act_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_element_tracker.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace coop::prop_act_state {
namespace {

namespace N  = coop::net;
namespace PF = coop::prop_act_families;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

constexpr size_t   kMaxHeld = 4096;        // the held states: the switch lane's bound
constexpr size_t   kBornCap = 1024;        // the births the game thread has not drained

N::Session* g_session = nullptr;
Counts g_counts;
dev::OnWriteFn g_onWrite = nullptr;

// The red of the census arm and the join arm (config_registry_rows_dev_prop_act_verb.inc), each read once: the host tells no change,
// and the host sends no snapshot.
bool StateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_state_off);
    return s;
}
bool SnapshotOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_snapshot_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// The state the clients were last told of each prop, as the family's signature: a change is sent when it differs. Written after
// a send that went out.
std::map<uint32_t, uint64_t> g_told;

// The change test. MTA tells element data only when it differs from what was set (MTA's
// CStaticFunctionDefinitions.cpp:1019); ours is the same compare on the family's signature, which a family may quantise: the hive's
// pollinate adds one honey per roll, so its honey counts in steps of ten (the payload still carries the exact value).
uint64_t Sig(const PF::Family& fam, const N::PropActStatePayload& p) {
    const int32_t v = fam.signature ? fam.signature(p.flags, p.value) : p.value;
    return (static_cast<uint64_t>(p.kind) << 40) | (static_cast<uint64_t>(p.flags) << 32) | static_cast<uint32_t>(v);
}

// `prop`'s state into `p`: false when it is no state family's prop, holds no element id or does not read.
bool Build(void* prop, const PF::Family*& fam, N::PropActStatePayload& p, bool join) {
    fam = prop && R::IsLive(prop) ? PF::StateFamilyOf(prop) : nullptr;
    p = N::PropActStatePayload{};
    if (!fam) return false;
    p.eid = EidOf(prop);
    p.kind = fam->stateKind;
    p.join = join ? 1 : 0;
    return p.eid != 0 && fam->read(prop, p.flags, p.value);
}

// `slot` below zero is every client. A broadcast reaches the peers whose world is ready only, as MTA's BroadcastOnlyJoined does
// (MTA's CStaticFunctionDefinitions.cpp:1034): a peer that is not ready is sent its snapshot at its edge.
bool Send(const PF::Family& fam, const N::PropActStatePayload& p, int slot) {
    if (!g_session || !g_session->connected()) return false;
    const bool ok = slot >= 0
                        ? g_session->SendReliableToSlot(slot, N::ReliableKind::PropActState, &p, sizeof(p))
                        : g_session->SendReliable(N::ReliableKind::PropActState, &p, sizeof(p));
    if (slot < 0 && ok) {
        g_told[p.eid] = Sig(fam, p);
        ++g_counts.changes;
    }
    return ok;
}

// ---- the host's births: a prop expressed with a state past its class's default is told once ----

std::mutex g_bornMutex;
uint32_t g_born[kBornCap];
size_t g_bornCount = 0;
std::atomic<size_t> g_bornPending{0};
std::atomic<bool> g_accepting{false};
std::atomic<bool> g_bornOverflowed{false};
bool g_subscribed = false;
bool g_subscribeSaid = false;

std::atomic<uint32_t> g_bornDroppedProps{0};

// MarkPropElement's callback, any thread: a prop of a state family is recognised by its class pointer alone and its eid queued, as
// dingus_sync does (anything else costs a pointer compare); the state is read on the game thread, never here. Nothing is queued
// while no client is connected: the host's own world load expresses every prop, and a joiner is sent its snapshot.
void OnExpressed(void* actor, EL::ElementId eid) {
    if (!g_accepting.load(std::memory_order_acquire)) return;
    if (!actor || !PF::StateFamilyOfClass(R::ClassOf(actor))) return;
    std::lock_guard<std::mutex> lk(g_bornMutex);
    if (g_bornCount >= kBornCap) {
        g_bornOverflowed.store(true, std::memory_order_release);
        g_bornDroppedProps.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_born[g_bornCount++] = static_cast<uint32_t>(eid);
    g_bornPending.store(g_bornCount, std::memory_order_release);
}

// The state of each state class as the game makes it, read once off the class's default object.
struct ClassDefault {
    const wchar_t* cls;
    bool tried = false;
    bool ok = false;
    uint8_t flags = 0;
    int32_t value = 0;
};
std::vector<ClassDefault> g_defaults;

bool IsDefaultState(const PF::Family& fam, void* prop, uint8_t flags, int32_t value) {
    void* const propClass = R::ClassOf(prop);
    size_t j = 0;
    for (const wchar_t* const* cls = fam.stateClasses; *cls; ++cls, ++j) {
        if (PF::StateClassPtr(fam, j) != propClass) continue;
        ClassDefault* d = nullptr;
        for (ClassDefault& e : g_defaults)
            if (e.cls == *cls) d = &e;
        if (!d) {
            g_defaults.push_back(ClassDefault{*cls});
            d = &g_defaults.back();
        }
        if (!d->tried) {
            d->tried = true;
            void* const cdo = R::FindClassDefaultObject(*cls);
            d->ok = cdo && fam.read(cdo, d->flags, d->value);
        }
        return d->ok && d->flags == flags && d->value == value;
    }
    return false;
}

void DrainBorn() {
    if (g_bornPending.load(std::memory_order_acquire) == 0 && !g_bornOverflowed.load(std::memory_order_acquire)) return;
    uint32_t taken[kBornCap];
    size_t n = 0;
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        for (; n < g_bornCount; ++n) taken[n] = g_born[n];
        g_bornCount = 0;
        g_bornPending.store(0, std::memory_order_release);
    }
    if (g_bornOverflowed.exchange(false)) {
        g_counts.bornDropped += g_bornDroppedProps.exchange(0, std::memory_order_relaxed);
        UE_LOGW("prop_act_state: the birth queue was full (%zu) -- a prop born past it is told at its next change or at the next "
                "joiner's snapshot (%u props dropped this session)", kBornCap, g_counts.bornDropped);
    }
    for (size_t i = 0; i < n; ++i) {
        void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(taken[i]), EL::ElementType::Prop);
        const PF::Family* fam = nullptr;
        N::PropActStatePayload p{};
        if (!Build(prop, fam, p, false) || IsDefaultState(*fam, prop, p.flags, p.value)) continue;
        const auto told = g_told.find(p.eid);
        if (told != g_told.end() && told->second == Sig(*fam, p)) continue;
        if (Send(*fam, p, -1)) ++g_counts.born;
    }
}

// ---- the client's held states ----

std::map<uint32_t, N::PropActStatePayload> g_held;
bool g_heldDropSaid = false;
bool g_rejectSaid[256] = {};
bool g_snapshotFailSaid[N::kMaxPeers] = {};

void Hold(const N::PropActStatePayload& p) {
    auto it = g_held.find(p.eid);
    if (it == g_held.end() && g_held.size() >= kMaxHeld) {
        ++g_counts.heldDropped;
        if (!g_heldDropSaid) {   // said once a session; the count is in the session-end line
            g_heldDropSaid = true;
            UE_LOGW("prop_act_state: CLIENT %zu states are held for copies not bound -- eid %u's is dropped (said once)", kMaxHeld,
                    p.eid);
        }
        return;
    }
    g_held[p.eid] = p;   // one per eid: a later state is newer
}

// The state onto `prop`, through its family. False when this copy is not live or not of the state's family.
bool Write(const PF::Family& fam, void* prop, const N::PropActStatePayload& p) {
    if (!prop || !R::IsLive(prop) || !PF::InStateClasses(fam, prop)) return false;
    fam.write(prop, p.flags, p.value, p.join != 0);
    ++g_counts.written;
    if (g_onWrite) g_onWrite(prop, p.kind, p.flags, p.value, p.join != 0);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    PF::InstallFamilies();
}

void Tick() {
    if (!g_session) return;
    const bool host = IsHost();
    g_accepting.store(host && g_session->connected(), std::memory_order_release);
    if (!host) return;
    UE_ASSERT_GAME_THREAD("prop_act_state::Tick");
    if (!g_subscribed) {
        g_subscribed = coop::prop_element_tracker::SubscribeHostPropExpressed(&OnExpressed);
        if (!g_subscribed && !g_subscribeSaid) {
            g_subscribeSaid = true;
            UE_LOGE("prop_act_state: the prop lane's subscriber table is full -- a prop born with a state is told at its next "
                    "change or at the next joiner's snapshot");
        }
    }
    DrainBorn();
}

void Changed(void* prop) {
    if (!IsHost() || !g_session->connected() || StateOff()) return;
    const PF::Family* fam = nullptr;
    N::PropActStatePayload p{};
    if (!Build(prop, fam, p, false)) return;
    const auto it = g_told.find(p.eid);
    if (it != g_told.end() && it->second == Sig(*fam, p)) return;
    Send(*fam, p, -1);
}

bool SendStateTo(uint8_t slot, void* prop) {
    if (!IsHost() || slot == 0) return false;
    const PF::Family* fam = nullptr;
    N::PropActStatePayload p{};
    if (!Build(prop, fam, p, false)) return false;
    const bool ok = Send(*fam, p, slot);
    if (ok) ++g_counts.resent;
    return ok;
}

namespace {

struct Snapshot {
    int slot;
    int sent = 0;
    int failed = 0;
};

void SnapshotVisit(void* ctx, void* prop) {
    Snapshot& s = *static_cast<Snapshot*>(ctx);
    const PF::Family* fam = nullptr;
    N::PropActStatePayload p{};
    if (!Build(prop, fam, p, true)) return;
    if (Send(*fam, p, s.slot)) ++s.sent;
    else ++s.failed;
}

}  // namespace

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    UE_ASSERT_GAME_THREAD("prop_act_state::SendJoinSnapshotForSlot");
    if (SnapshotOff()) {
        UE_LOGW("prop_act_state: HOST prop_act_snapshot_off -- joining slot %d is sent no prop state", slot);
        return;
    }
    Snapshot s{slot};
    for (size_t f = 0; f < PF::StateFamilyCount(); ++f)
        for (const wchar_t* const* cls = PF::StateFamilyAt(f).stateClasses; *cls; ++cls)
            ue_wrap::world_instances::ForEach(*cls, &SnapshotVisit, &s);
    g_counts.snapshot += static_cast<uint32_t>(s.sent);
    g_counts.snapshotFailed += static_cast<uint32_t>(s.failed);
    if (s.failed && slot < static_cast<int>(N::kMaxPeers) && !g_snapshotFailSaid[slot]) {
        g_snapshotFailSaid[slot] = true;
        UE_LOGW("prop_act_state: HOST %d props could not be sent to joining slot %d -- its copies keep the class default until their "
                "next change (said once for the slot)", s.failed, slot);
    }
    if (s.sent) UE_LOGI("prop_act_state: HOST sent %d props to joining slot %d", s.sent, slot);
}

void OnState(const N::PropActStatePayload& p) {
    if (!IsClient()) return;
    ++g_counts.received;
    const PF::Family* const fam = PF::FindState(p.kind);
    if (!fam || !fam->valid(p.flags, p.value)) {
        ++g_counts.rejected;
        if (!g_rejectSaid[p.kind]) {
            g_rejectSaid[p.kind] = true;
            UE_LOGW("prop_act_state: CLIENT a state of kind %u is refused -- %s (said once per kind)", static_cast<unsigned>(p.kind),
                    fam ? "its flags and value are not the family's" : "no family owns the kind");
        }
        return;
    }
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (Write(*fam, prop, p)) {
        g_held.erase(p.eid);   // a state written is newer than any held for the prop
        return;
    }
    Hold(p);
}

void OnBound(uint32_t eid, void* actor) {
    if (!IsClient() || !actor || g_held.empty()) return;
    const auto it = g_held.find(eid);
    if (it == g_held.end()) return;
    const N::PropActStatePayload h = it->second;
    g_held.erase(it);
    if (const PF::Family* const fam = PF::FindState(h.kind)) Write(*fam, actor, h);
}

void OnClientWorldReady() {
    g_held.clear();
}

void OnDisconnect() {
    if (g_counts.changes || g_counts.snapshot || g_counts.received)
        UE_LOGI("prop_act_state: session end -- changes %u, snapshot %u, resent %u, born %u (dropped %u); received %u, written %u, "
                "held %zu (dropped %u), rejected %u", g_counts.changes, g_counts.snapshot, g_counts.resent, g_counts.born,
                g_counts.bornDropped, g_counts.received, g_counts.written, g_held.size(), g_counts.heldDropped, g_counts.rejected);
    OnClientWorldReady();
    g_told.clear();
    g_counts = Counts{};
    g_accepting.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        g_bornCount = 0;
        g_bornPending.store(0, std::memory_order_release);
    }
    g_bornOverflowed.store(false, std::memory_order_release);
    for (bool& said : g_rejectSaid) said = false;
    g_heldDropSaid = false;
    for (bool& said : g_snapshotFailSaid) said = false;
    g_bornDroppedProps.store(0, std::memory_order_relaxed);
}

namespace dev {

void SetOnWrite(OnWriteFn fn) { g_onWrite = fn; }

bool Seed(void* prop, uint8_t flags, int32_t value) {
    const PF::Family* const fam = IsHost() && prop && R::IsLive(prop) ? PF::StateFamilyOf(prop) : nullptr;
    if (!fam) return false;
    fam->write(prop, flags, value, false);
    Changed(prop);
    return true;
}

}  // namespace dev

}  // namespace coop::prop_act_state
