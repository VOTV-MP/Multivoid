// coop/props/prop_act_state.cpp -- see coop/props/prop_act_state.h.

#include "coop/props/prop_act_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_element_tracker.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace coop::prop_act_state {
namespace {

namespace N  = coop::net;
namespace PF = coop::prop_act_families;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;

constexpr size_t   kMaxHeld = 4096;        // the bound of the states held for copies not bound yet

N::Session* g_session = nullptr;
Counts g_counts;
dev::OnWriteFn g_onWrite = nullptr;
// The snapshot states by kind: sent to joiners (HOST) and taken as a joiner's (CLIENT), so a drill counts its own family's alone.
uint32_t g_sentByKind[256] = {};
uint32_t g_joinedByKind[256] = {};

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
// The birth arm's red: the host's born queue sends nothing (prop_act_state_off gates the change path beside it).
bool BornOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_born_off);
    return s;
}
// The bind drill's red: a state held for a copy not bound is written at the bind as the live state it arrived as.
bool BindLive() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_bind_live);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// A prop's state is keyed by its element id and its kind: a class carries one LEVEL kind and any number of EVENT kinds, as MTA keys
// element data by (element, name) (CStaticFunctionDefinitions.cpp:1019-1030).
uint64_t Key(uint32_t eid, uint8_t kind) { return (static_cast<uint64_t>(eid) << 8) | kind; }

// The state the clients were last told of each prop's level, as the family's signature: a change is sent when it differs. Written
// after a send that went out.
std::map<uint64_t, uint64_t> g_told;

// The states told to every client, by (eid, kind): the drills read one prop's own count, where Counts::changes is every prop's.
std::map<uint64_t, uint32_t> g_toldCount;

// The change test. MTA tells element data only when it differs from what was set (MTA's
// CStaticFunctionDefinitions.cpp:1019); ours is the same compare on the family's signature, which a family may quantise: the hive's
// pollinate adds one honey per roll, so its honey counts in steps of ten (the payload still carries the exact bytes). A family
// that does not quantise is compared on a hash of its bytes.
uint64_t Sig(const PF::Family& fam, const N::PropActStatePayload& p) {
    uint64_t h = 0xcbf29ce484222325ull;   // FNV-1a
    if (fam.signature) {
        h = fam.signature(p.bytes, p.len);
    } else {
        for (uint8_t i = 0; i < p.len; ++i) h = (h ^ p.bytes[i]) * 0x100000001b3ull;
    }
    return h ^ (static_cast<uint64_t>(p.kind) * 0x9E3779B97F4A7C15ull);
}

// The bytes a state message carries: its 8-byte head and `len` of state.
int WireSize(const N::PropActStatePayload& p) { return static_cast<int>(offsetof(N::PropActStatePayload, bytes)) + p.len; }

// The family of `prop`'s state of `kind`: 0 is its level, any other the kind's own (an event beside the level), which must be a
// family of the prop's class. Null for a prop that is none.
const PF::Family* FamilyFor(void* prop, uint8_t kind) {
    if (!prop || !R::IsLive(prop)) return nullptr;
    if (kind == 0) return PF::StateFamilyOf(prop);
    const PF::Family* const fam = PF::FindState(kind);
    return fam && PF::InStateClasses(*fam, prop) ? fam : nullptr;
}

// The live actor an element id names, for a state of `fam`: a class family's is a Prop; an aspect's is whatever the element is (a
// prop, a world actor), taken by the element's own type, so the aspect need not know which.
void* ActorOf(const PF::Family& fam, uint32_t eid) {
    if (!fam.aspect) return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    const EL::Element* const el = EL::Registry::Get().Get(static_cast<EL::ElementId>(eid));
    return el ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), el->GetType()) : nullptr;
}

// `prop`'s state of `fam` into `p`: false when it holds no element id or does not read.
bool Build(void* prop, const PF::Family* fam, N::PropActStatePayload& p, bool join) {
    p = N::PropActStatePayload{};
    if (!fam) return false;
    p.eid = EidOf(prop);
    p.kind = fam->stateKind;
    p.join = join ? 1 : 0;
    uint8_t len = 0;
    if (p.eid == 0 || !fam->read(prop, p.bytes, len) || len > PF::kMaxStateBytes) return false;
    p.len = len;
    return true;
}

// `slot` below zero is every client. A broadcast reaches the peers whose world is ready only, as MTA's BroadcastOnlyJoined does
// (MTA's CStaticFunctionDefinitions.cpp:1034): a peer that is not ready is sent its snapshot at its edge. An event is never
// recorded as told: it is a level of nothing, and its next occurrence is told as this one was.
bool Send(const PF::Family& fam, const N::PropActStatePayload& p, int slot) {
    if (!g_session || !g_session->connected()) return false;
    const int size = WireSize(p);
    const bool ok = slot >= 0 ? g_session->SendReliableToSlot(slot, N::ReliableKind::PropActState, &p, size)
                              : g_session->SendReliable(N::ReliableKind::PropActState, &p, size);
    if (slot < 0 && ok) {
        if (!fam.event) g_told[Key(p.eid, p.kind)] = Sig(fam, p);
        ++g_counts.changes;
        ++g_toldCount[Key(p.eid, p.kind)];
    }
    return ok;
}

// ---- the host's births: a prop expressed with a state past its class's default is told once ----

std::mutex g_bornMutex;
std::vector<uint32_t> g_born;    // filled by the callback under the mutex
std::vector<uint32_t> g_taken;   // the game thread's copy: swapped with g_born, so both keep their capacity
std::atomic<size_t> g_bornPending{0};
std::atomic<bool> g_accepting{false};
bool g_subscribed = false;
bool g_subscribeSaid = false;

// MarkPropElement's callback, any thread: a prop of a state family is recognised by its class pointer alone and its eid queued, as
// dingus_sync does (anything else costs a pointer compare); the state is read on the game thread, never here. Nothing is queued
// while no client is connected: the host's own world load expresses every prop, and a joiner is sent its snapshot. The queue
// grows and is drained whole, so no birth is dropped.
void OnExpressed(void* actor, EL::ElementId eid) {
    if (!g_accepting.load(std::memory_order_acquire)) return;
    if (!actor || !PF::StateFamilyOfClass(R::ClassOf(actor))) return;
    std::lock_guard<std::mutex> lk(g_bornMutex);
    g_born.push_back(static_cast<uint32_t>(eid));
    g_bornPending.store(g_born.size(), std::memory_order_release);
}

// The state of each state class as the game makes it, read once off the class's default object. A descendant class of a family's
// named classes has its own default object, found by the class's own name.
struct ClassDefault {
    std::wstring cls;
    bool tried = false;
    bool ok = false;
    uint8_t len = 0;
    uint8_t bytes[PF::kMaxStateBytes] = {};
};
std::vector<ClassDefault> g_defaults;

bool IsDefaultState(const PF::Family& fam, void* prop, const uint8_t* bytes, uint8_t len) {
    const std::wstring cls = PF::ResolvedClassName(fam, R::ClassOf(prop));
    if (cls.empty()) return false;
    ClassDefault* d = nullptr;
    for (ClassDefault& e : g_defaults)
        if (e.cls == cls) d = &e;
    if (!d) {
        g_defaults.push_back(ClassDefault{cls});
        d = &g_defaults.back();
    }
    if (!d->tried) {
        d->tried = true;
        void* const cdo = R::FindClassDefaultObject(cls.c_str());
        d->ok = cdo && fam.read(cdo, d->bytes, d->len);
    }
    return d->ok && d->len == len && std::memcmp(d->bytes, bytes, len) == 0;
}

void DrainBorn() {
    if (g_bornPending.load(std::memory_order_acquire) == 0) return;
    const bool bornOff = BornOff();
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        g_taken.swap(g_born);
        g_born.clear();
        g_bornPending.store(0, std::memory_order_release);
    }
    for (const uint32_t eid : g_taken) {
        void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
        const PF::Family* const fam = FamilyFor(prop, 0);
        N::PropActStatePayload p{};
        if (bornOff || !Build(prop, fam, p, false) || IsDefaultState(*fam, prop, p.bytes, p.len)) continue;
        const auto told = g_told.find(Key(p.eid, p.kind));
        if (told != g_told.end() && told->second == Sig(*fam, p)) continue;
        if (Send(*fam, p, -1)) ++g_counts.born;
    }
    g_taken.clear();
}

// ---- the client's held states ----

std::map<uint64_t, N::PropActStatePayload> g_held;   // by Key(eid, kind): a level kind, never an event
bool g_heldDropSaid = false;
bool g_rejectSaid[256] = {};
bool g_bindRefuseSaid[256] = {};
bool g_snapshotFailSaid[N::kMaxPeers] = {};

void Hold(const N::PropActStatePayload& p) {
    auto it = g_held.find(Key(p.eid, p.kind));
    if (it == g_held.end() && g_held.size() >= kMaxHeld) {
        ++g_counts.heldDropped;
        if (!g_heldDropSaid) {   // said once a session; the count is in the session-end line
            g_heldDropSaid = true;
            UE_LOGW("prop_act_state: CLIENT %zu states are held for copies not bound -- eid %u's is dropped (said once)", kMaxHeld,
                    p.eid);
        }
        return;
    }
    g_held[Key(p.eid, p.kind)] = p;   // one per eid and kind: a later state is newer
}

// The state onto `prop`, through its family. False when this copy is not live or not of the state's family, or the family's own
// write did not land.
bool Write(const PF::Family& fam, void* prop, const N::PropActStatePayload& p) {
    if (!prop || !R::IsLive(prop) || !PF::InStateClasses(fam, prop)) return false;
    if (!fam.write(prop, p.bytes, p.len, p.join != 0)) return false;
    // A client that reports this kind holds what it took as it holds what it reported: Report sends only a state that differs.
    if (fam.acceptReport) g_told[Key(p.eid, p.kind)] = Sig(fam, p);
    ++g_counts.written;
    if (g_onWrite) g_onWrite(prop, p.kind, p.bytes, p.len, p.join != 0);
    return true;
}

// The states held for `eid`, written onto `actor` now: one goes only once it landed. A write can reach into the game and move the
// held map, so each state is copied out, written, and erased by its key: no iterator or reference is kept across the write. At the
// bind (`atBind`) the change happened before this copy existed, so the state is written as a snapshot (join set: no transition, no
// click) whatever flag it came with; a family's own retry keeps the flag the state arrived with.
void TryHeld(uint32_t eid, void* actor, bool atBind) {
    uint64_t at = Key(eid, 0);
    for (;;) {
        const auto it = g_held.lower_bound(at);
        if (it == g_held.end() || it->first > Key(eid, 0xFF)) return;
        const uint64_t key = it->first;
        N::PropActStatePayload held = it->second;
        at = key + 1;
        if (atBind && !BindLive()) held.join = 1;
        const PF::Family* const fam = PF::FindState(held.kind);
        if (!fam || Write(*fam, actor, held)) {
            g_held.erase(key);
            continue;
        }
        if (atBind && !g_bindRefuseSaid[held.kind]) {
            g_bindRefuseSaid[held.kind] = true;
            UE_LOGI("prop_act_state: CLIENT the family's write of a held state of kind %u was refused at eid %u's bind -- it stays held "
                    "for the family's own retry (said once per kind)", static_cast<unsigned>(held.kind), eid);
        }
    }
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
    // The classes' resolution follows the class index each tick (a descendant's first instance, a class that finished loading), so
    // the births' class test off the game thread reads a set that has it.
    PF::RefreshStateClasses();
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

bool Changed(void* prop, uint8_t kind) {
    if (!IsHost() || !g_session->connected() || StateOff()) return false;
    const PF::Family* const fam = FamilyFor(prop, kind);
    N::PropActStatePayload p{};
    if (!Build(prop, fam, p, false)) return false;
    if (!fam->event) {   // an event is told every time it happens: no change test
        const auto it = g_told.find(Key(p.eid, p.kind));
        if (it != g_told.end() && it->second == Sig(*fam, p)) return false;
    }
    return Send(*fam, p, -1);
}

bool Report(void* prop, uint8_t kind) {
    if (!IsClient() || !g_session->connected()) return false;
    const PF::Family* const fam = FamilyFor(prop, kind);
    N::PropActStatePayload p{};
    if (!fam || !fam->acceptReport || !Build(prop, fam, p, false)) return false;
    const auto it = g_told.find(Key(p.eid, p.kind));
    if (it != g_told.end() && it->second == Sig(*fam, p)) return false;
    if (!g_session->SendReliable(N::ReliableKind::PropActState, &p, WireSize(p))) return false;
    g_told[Key(p.eid, p.kind)] = Sig(*fam, p);
    ++g_counts.reported;
    return true;
}

namespace {
bool g_reportRefuseSaid[256] = {};
// Each family's report budget per slot, the state engine's own: the asks' buckets are the judge's (prop_act_judge), and the state
// engine keeps its own so the engine stays below the verbs that use it.
coop::net::IntentBucket g_reportBuckets[PF::kMaxFamilies][N::kMaxPeers];

bool TakeReportBudget(const PF::Family& fam, uint8_t slot) {
    const size_t i = PF::IndexOf(fam.id);
    if (i >= PF::kMaxFamilies || slot >= N::kMaxPeers) return false;
    if (fam.budget.burst == 0.0f && fam.budget.perSecond == 0.0f) return true;   // a family with no budget charges nothing
    return g_reportBuckets[i][slot].Take(fam.budget, coop::net::NowMs());
}

void RefuseReport(uint8_t slot, const N::PropActStatePayload& p, const char* why) {
    ++g_counts.reportsRefused;
    if (g_reportRefuseSaid[p.kind]) return;
    g_reportRefuseSaid[p.kind] = true;
    UE_LOGW("prop_act_state: HOST slot %u's report of kind %u on eid %u is refused -- %s (said once per kind)", static_cast<unsigned>(slot),
            static_cast<unsigned>(p.kind), p.eid, why);
}
}  // namespace

void OnReport(uint8_t slot, const N::PropActStatePayload& p) {
    if (!IsHost()) return;
    ++g_counts.reports;
    const PF::Family* const fam = PF::FindState(p.kind);
    if (!fam || !fam->acceptReport || fam->event) return RefuseReport(slot, p, "no family takes a client's report of the kind");
    // A slot past the family's budget costs the host no more than this count and one line: it is the flood, so it is not answered.
    if (!TakeReportBudget(*fam, slot)) {
        ++g_counts.reportsOverBudget;
        return RefuseReport(slot, p, "the slot is past the family's budget of reports");
    }
    if (p.join != 0 || !fam->valid(p.bytes, p.len)) return RefuseReport(slot, p, "its bytes are not the family's");
    void* const prop = ActorOf(*fam, p.eid);
    if (!prop || !R::IsLive(prop)) return RefuseReport(slot, p, "the element is gone");
    N::PropActStatePayload out = p;
    const PF::Family::ReportVerdict verdict = fam->acceptReport(slot, prop, out.bytes, out.len);
    if (verdict == PF::Family::ReportVerdict::Refused) {
        // The sender is answered with the state the host holds, as a refused ask is (prop_act_host): its copy is put right, and it
        // sends nothing more of a figure the host did not take (MTA's server sends the value back to the source it refused,
        // CGame.cpp:2745-2752).
        RefuseReport(slot, p, "the family's judge refused it");
        SendStateTo(slot, prop, p.kind);
        return;
    }
    ++g_counts.reportsTaken;
    if (verdict == PF::Family::ReportVerdict::Quiet) {   // the host's copy took it; it moved less than the family tells
        ++g_counts.reportsQuiet;
        return;
    }
    // Every client but the sender: its own copy is the truth of what it reported, and the host's value may be older than its next.
    if (g_session->SendReliable(N::ReliableKind::PropActState, &out, WireSize(out), slot)) {
        g_told[Key(out.eid, out.kind)] = Sig(*fam, out);
        ++g_counts.changes;
        ++g_toldCount[Key(out.eid, out.kind)];
    }
}

bool SendStateTo(uint8_t slot, void* prop, uint8_t kind) {
    if (!IsHost() || slot == 0) return false;
    const PF::Family* const fam = FamilyFor(prop, kind);   // the level by default: an event is not a state to repeat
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
    const PF::Family* aspect = nullptr;   // the aspect whose own provider is visiting; null for the class sweep
};

void SnapshotVisit(void* ctx, void* prop) {
    Snapshot& s = *static_cast<Snapshot*>(ctx);
    if (s.aspect && (!prop || !R::IsLive(prop))) return;
    const PF::Family* const fam = s.aspect ? s.aspect : FamilyFor(prop, 0);   // the level kind of the class, or the aspect's
    N::PropActStatePayload p{};
    if (!Build(prop, fam, p, true)) return;
    if (Send(*fam, p, s.slot)) {
        ++s.sent;
        ++g_sentByKind[p.kind];
    }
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
    PF::RefreshStateClasses();
    for (size_t f = 0; f < PF::StateFamilyCount(); ++f) {
        if (PF::StateFamilyAt(f).event) continue;   // an event has no level for a joiner to take
        if (PF::StateFamilyAt(f).aspect) {   // an aspect holds no classes: its own provider names the elements to send
            s.aspect = &PF::StateFamilyAt(f);
            s.aspect->snapshotVisit(&SnapshotVisit, &s);
            s.aspect = nullptr;
            continue;
        }
        for (const std::wstring& cls : PF::ResolvedClassNames(PF::StateFamilyAt(f)))   // the named classes and their loaded descendants
            ue_wrap::world_instances::ForEach(cls.c_str(), &SnapshotVisit, &s);
    }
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
    if (!fam || !fam->valid(p.bytes, p.len) || (fam->event && p.join != 0)) {
        ++g_counts.rejected;
        if (!g_rejectSaid[p.kind]) {
            g_rejectSaid[p.kind] = true;
            UE_LOGW("prop_act_state: CLIENT a state of kind %u is refused -- %s (said once per kind)", static_cast<unsigned>(p.kind),
                    fam ? "its bytes are not the family's" : "no family owns the kind");
        }
        return;
    }
    if (p.join != 0) ++g_joinedByKind[p.kind];
    void* const prop = ActorOf(*fam, p.eid);
    if (Write(*fam, prop, p)) {
        if (!fam->event) g_held.erase(Key(p.eid, p.kind));   // a level written is newer than any held of its kind; an event touches none
        return;
    }
    if (!fam->event) Hold(p);   // an event happened at its moment: a copy not there to take it does not take it later
}

void Retry(void* prop, uint32_t eid) {
    if (!IsClient() || !prop || g_held.empty()) return;
    const bool atBind = eid != 0;      // a bind knows its eid; a family's own event knows the prop only
    if (eid == 0) eid = EidOf(prop);
    if (eid != 0) TryHeld(eid, prop, atBind);
}

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_held.size());
    return c;
}

uint32_t SnapshotSentOf(uint8_t kind) { return g_sentByKind[kind]; }

uint32_t SnapshotTakenOf(uint8_t kind) { return g_joinedByKind[kind]; }

uint32_t HeldOf(uint8_t kind) {
    uint32_t n = 0;
    for (const auto& held : g_held)
        if (held.second.kind == kind) ++n;
    return n;
}

void ForEachHeld(uint8_t kind, HeldFn fn, void* ctx) {
    if (!fn) return;
    for (const auto& held : g_held)
        if (held.second.kind == kind) fn(held.second.bytes, held.second.len, ctx);
}

void SeedHeldForSelftest(uint32_t eid, uint8_t kind, const uint8_t* bytes, uint8_t len) {
    N::PropActStatePayload p{};
    if (!bytes || len > sizeof(p.bytes)) return;
    p.eid = eid;
    p.kind = kind;
    p.len = len;
    std::memcpy(p.bytes, bytes, len);
    Hold(p);
}

void ForgetElement(uint32_t eid) {
    for (auto it = g_told.lower_bound(Key(eid, 0)); it != g_told.end() && it->first <= Key(eid, 0xFF);) it = g_told.erase(it);
}

void OnClientWorldReady() {
    g_held.clear();
    g_told.clear();   // what a client took and reported belongs to the world left: the ids of the new one are not those elements
    for (size_t f = 0; f < PF::StateFamilyCount(); ++f)
        if (PF::StateFamilyAt(f).onWorldReady) PF::StateFamilyAt(f).onWorldReady();
}

void OnPeerGone(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    for (auto& family : g_reportBuckets) family[slot].Reset();
}

void OnDisconnect() {
    if (g_counts.changes || g_counts.snapshot || g_counts.received)
        UE_LOGI("prop_act_state: session end -- changes %u, snapshot %u, resent %u, born %u; received %u, written %u, "
                "held %zu (dropped %u), rejected %u; reported %u, reports %u (taken %u, of those quiet %u; refused %u, of those over "
                "budget %u)", g_counts.changes, g_counts.snapshot, g_counts.resent, g_counts.born, g_counts.received,
                g_counts.written, g_held.size(), g_counts.heldDropped, g_counts.rejected, g_counts.reported, g_counts.reports,
                g_counts.reportsTaken, g_counts.reportsQuiet, g_counts.reportsRefused, g_counts.reportsOverBudget);
    OnClientWorldReady();
    for (auto& family : g_reportBuckets)
        for (coop::net::IntentBucket& b : family) b.Reset();
    g_told.clear();
    g_toldCount.clear();
    g_counts = Counts{};
    std::fill(std::begin(g_sentByKind), std::end(g_sentByKind), 0u);
    std::fill(std::begin(g_joinedByKind), std::end(g_joinedByKind), 0u);
    g_accepting.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        g_born.clear();
        g_bornPending.store(0, std::memory_order_release);
    }
    for (bool& said : g_rejectSaid) said = false;
    for (bool& said : g_bindRefuseSaid) said = false;
    for (bool& said : g_reportRefuseSaid) said = false;
    g_heldDropSaid = false;
    for (bool& said : g_snapshotFailSaid) said = false;
}

namespace dev {

void SetOnWrite(OnWriteFn fn) { g_onWrite = fn; }

uint32_t ToldOf(uint32_t eid, uint8_t kind) {
    const auto it = g_toldCount.find(Key(eid, kind));
    return it == g_toldCount.end() ? 0u : it->second;
}

bool Seed(void* prop, const uint8_t* bytes, uint8_t len) {
    const PF::Family* const fam = IsHost() && prop && R::IsLive(prop) ? PF::StateFamilyOf(prop) : nullptr;
    if (!fam || !bytes || !fam->write(prop, bytes, len, false)) return false;
    Changed(prop, 0);
    return true;
}

bool HoldLive(uint32_t eid, uint8_t kind, const uint8_t* bytes, uint8_t len) {
    const PF::Family* const fam = IsClient() ? PF::FindState(kind) : nullptr;
    if (!fam || !bytes || eid == 0 || !fam->valid(bytes, len)) return false;
    N::PropActStatePayload p{};
    p.eid = eid;
    p.kind = kind;
    p.len = len;
    std::memcpy(p.bytes, bytes, len);
    Hold(p);
    return true;
}

}  // namespace dev

}  // namespace coop::prop_act_state
