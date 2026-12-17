// coop/props/prop_act_health.cpp -- see coop/props/prop_act_health.h.

#include "coop/props/prop_act_health.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/death_seam.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::prop_act_health {
namespace {

namespace N  = coop::net;
namespace PF = coop::prop_act_families;
namespace PAS = coop::prop_act_state;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace F  = ue_wrap::prop;

UE_FACT_FN(kRowImpact, "prop_act_health", L"comp_physicsImpact_C", L"impactDamage", Declared);
UE_FACT_FN(kRowFire, "prop_act_health", L"comp_physicsImpact_C", L"fireDamage", Declared);
UE_FACT_FN(kRowDingus, "prop_act_health", L"prop_dingus_C", L"fireDamage", Declared);
UE_FACT_FN(kRowGrunt, "prop_act_health", L"prop_grunt_C", L"receivedPhyiscsDamage", Declared);
UE_FACT_FN(kRowTape, "prop_act_health", L"prop_officetape_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowLoad, "prop_act_health", L"prop_C", L"loadData", Declared);

constexpr int kTagImpact = 0x50414801, kTagFire = 0x50414802, kTagDingus = 0x50414803, kTagGrunt = 0x50414804,
              kTagTape = 0x50414805, kTagLoad = 0x50414806;   // "PAH" 1..6

constexpr size_t kMaxMarks = 4096;   // the marks held between two drains
constexpr size_t kMaxLast = 4096;    // the elements whose last health this peer keeps
constexpr float kQuantum = 0.5f;     // a change is sent when it moved by more than this, or reached the full figure or 0

N::Session* g_session = nullptr;
Counts g_counts;
bool g_registered = false, g_settled = false, g_active = false;
int g_refused = 0;   // watches the gate refused at registration: they have no table entry to settle on
enum Cause : int { kDroppedMark, kDroppedLast, kUnreadable, kRefAuthor, kRefRaise, kRaiseAuthored, kRefStale, kDeathSeam, kNoComponent,
                   kCauseCount };
bool g_said[kCauseCount] = {};

std::unordered_set<uint32_t> g_dirty;     // the element ids marked since the last drain
std::unordered_set<uint32_t> g_raised;    // HOST: the marked ids whose mark is the host's own raise (a subset of g_dirty)
std::vector<uint32_t> g_work;             // the drain's copy: both keep their capacity
// CLIENT: the copies a held row could not be written onto because they have no physicsImpact component yet, and the tick's copy of them.
std::unordered_set<uint32_t> g_noComponent;
std::vector<uint32_t> g_retry;
std::unordered_map<uint32_t, float> g_last;   // by element id: what this peer last sent, took or accepted
// By element id: the sync-time context of a prop whose health the host raised. HOST: the count of its raises (a byte, 0 when it has
// none). CLIENT: the count the last row it took carried. No entry is a context of 0.
std::unordered_map<uint32_t, uint8_t> g_context;

// The drill's reds, each read once: the drain sends nothing; a loadData leaves the copy at its reset figure.
bool Off() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_health_off);
    return s;
}
bool InitOrderOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_health_init_order_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// True the first time a cause is asked, so its line is said once a session.
bool First(Cause c) {
    if (g_said[c]) return false;
    g_said[c] = true;
    return true;
}

// Remember what this peer last sent or took of `eid`. A full table keeps what it has: the element's next change is then read
// against its full figure, and the miss is counted in a said line.
void Remember(uint32_t eid, float health) {
    if (eid == 0) return;   // a copy with no element id has no row to remember
    const auto it = g_last.find(eid);
    if (it != g_last.end()) {
        it->second = health;
        return;
    }
    if (g_last.size() >= kMaxLast) {
        if (First(kDroppedLast))
            UE_LOGW("prop_act_health: %zu elements already have a remembered health -- the next one's is not kept (said once)", kMaxLast);
        return;
    }
    g_last.emplace(eid, health);
}

uint8_t ContextOf(uint32_t eid) {
    const auto it = g_context.find(eid);
    return it == g_context.end() ? uint8_t{0} : it->second;
}

void SetContext(uint32_t eid, uint8_t context) {
    if (eid == 0) return;
    if (context == 0) g_context.erase(eid);
    else g_context[eid] = context;
}

// A change worth sending: it differs, and either moved by more than the quantum or reached the full figure or 0 exactly (a
// repair from 99.6 to 100 moves 0.4 and must still arrive).
bool Moved(float health, float last, float full) {
    if (health == last) return false;
    return std::fabs(health - last) > kQuantum || health >= full || health <= 0.f;
}

// ---- who authors a prop's physics on the host ----

// The client slot that authors `prop`'s physics now: the syncer row's slot (a push, a throw) or the slot whose hand drive holds
// it; 0 when the host authors it.
uint8_t AuthorSlotOf(void* prop, uint32_t eid) {
    if (const uint8_t s = coop::prop_drive_host::ClientSyncerOf(eid)) return s;
    const int d = coop::remote_prop::DrivingSlotOf(prop, 0);
    return d > 0 ? static_cast<uint8_t>(d) : 0;
}

bool AuthoredBy(void* prop, uint32_t eid, uint8_t slot) {
    return coop::prop_drive_host::ClientSyncerOf(eid) == slot || coop::remote_prop::IsDrivenBy(prop, slot);
}

// ---- the aspect ----

// The state's bytes: the health as a float, then the prop's context byte (the host's own count of its raises; a client's the one it
// last took, which its report carries back).
bool ReadHealth(void* prop, uint8_t* buf, uint8_t& len) {
    float h = 0.f;
    if (!F::ReadImpactHealth(prop, h) || !std::isfinite(h)) return false;
    std::memcpy(buf, &h, sizeof(h));
    buf[sizeof(h)] = ContextOf(EidOf(prop));
    len = kHealthBytes;
    return true;
}

// CLIENT: the host's (or the relayed author's) health onto this copy: the component's field, with no call, and the context the row
// carries. False when the copy has no component yet, and the row is held for the bind.
bool WriteHealth(void* prop, const uint8_t* buf, uint8_t len, bool /*join*/) {
    float h = 0.f;
    if (len != kHealthBytes) return false;
    std::memcpy(&h, buf, sizeof(h));
    const uint32_t eid = EidOf(prop);
    if (!F::WriteImpactHealth(prop, h)) {
        // The copy has no component yet: its row stays held (the state engine), and the tick tries it again until the component is
        // there. loadData's own post watch is not that retry: it runs once, and a copy that gets its component after it is not seen.
        if (eid != 0 && g_noComponent.size() < kMaxLast && g_noComponent.insert(eid).second && First(kNoComponent))
            UE_LOGI("prop_act_health: CLIENT a health row for eid %u is held: its copy has no physicsImpact yet; it is written when "
                    "the component is there (said once)", eid);
        return false;
    }
    g_noComponent.erase(eid);
    Remember(eid, h);
    SetContext(eid, buf[sizeof(h)]);
    ++g_counts.applied;
    return true;
}

// The receive check of a client: the length and a finite float. The bound is the host's, on a client's report (AcceptReport); the
// host's word is not bounded here, since a refused row would be held for every later bind.
bool ValidHealth(const uint8_t* buf, uint8_t len) {
    float h = 0.f;
    if (len != kHealthBytes) return false;
    std::memcpy(&h, buf, sizeof(h));
    return std::isfinite(h);
}

// HOST: each prop whose health is below its full figure, to the joiner, and each the host raised (its context is not 0: a joiner's
// first report of it must carry the context, though it is at full health now). The props are the element table's own, so no world
// walk.
void SnapshotHealth(void (*emit)(void* ctx, void* actor), void* ctx) {
    std::vector<EL::Registry::ActorIdPair> props;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, props);
    uint32_t rows = 0;
    for (const EL::Registry::ActorIdPair& p : props) {
        float h = 0.f, full = 0.f;
        if (!p.actor || p.mirror || !F::ReadImpactHealth(p.actor, h) || !F::ReadImpactMaxHealth(p.actor, full)) continue;
        if (!std::isfinite(h) || (!(h < full) && ContextOf(static_cast<uint32_t>(p.id)) == 0)) continue;
        emit(ctx, p.actor);
        Remember(static_cast<uint32_t>(p.id), h);
        ++rows;
    }
    g_counts.snapshotRows += rows;
    UE_LOGI("prop_act_health: HOST %u damaged or raised props of %zu are in the join snapshot", rows, props.size());
}

// The figure's step: two healths are the same to the wire when they fall in one quantum.
float Step(float health) { return std::floor(health / kQuantum); }

// HOST: a client's report. The sender authors the prop on the host's record, the context is the one the host holds (a report sent
// before the host's last raise is dropped), the value is no higher than the host's own by a quantum (a client lowers health by damage;
// only the host raises it) and it is bounded at 0. The host's copy takes it, never above its own figure. It is relayed when it moved by
// more than the quantum against what the clients were last told.
PF::Family::ReportVerdict AcceptReport(uint8_t slot, void* prop, uint8_t* buf, uint8_t len) {
    using Verdict = PF::Family::ReportVerdict;
    float v = 0.f;
    if (len != kHealthBytes) return Verdict::Refused;
    std::memcpy(&v, buf, sizeof(v));
    const uint8_t context = buf[sizeof(v)];
    const uint32_t eid = EidOf(prop);
    if (eid == 0 || !AuthoredBy(prop, eid, slot)) {
        ++g_counts.refusedAuthor;
        if (First(kRefAuthor))
            UE_LOGW("prop_act_health: HOST a client's health report for a prop it does not author is refused (slot %u, eid %u; counted, "
                    "said once)", static_cast<unsigned>(slot), eid);
        return Verdict::Refused;
    }
    float cur = 0.f, full = 0.f;
    if (!F::ReadImpactHealth(prop, cur) || !F::ReadImpactMaxHealth(prop, full) || !std::isfinite(cur) || !std::isfinite(full)) {
        ++g_counts.refusedUnread;
        if (First(kUnreadable)) UE_LOGW("prop_act_health: a prop's health does not read (eid %u; said once)", eid);
        return Verdict::Refused;
    }
    if (context != ContextOf(eid)) {
        ++g_counts.refusedStale;
        if (First(kRefStale))
            UE_LOGW("prop_act_health: HOST a client's health report of a context the host has raised past is refused (slot %u, eid %u, "
                    "context %u of %u; counted, said once)", static_cast<unsigned>(slot), eid, static_cast<unsigned>(context),
                    static_cast<unsigned>(ContextOf(eid)));
        return Verdict::Refused;
    }
    if (Step(v) > Step(cur)) {
        ++g_counts.refusedRaise;
        if (First(kRefRaise))
            UE_LOGW("prop_act_health: HOST a client's health report above the host's own figure is refused (slot %u, eid %u; counted, "
                    "said once)", static_cast<unsigned>(slot), eid);
        return Verdict::Refused;
    }
    v = std::min(v, cur);
    if (v < 0.f) v = 0.f;
    std::memcpy(buf, &v, sizeof(v));
    if (!F::WriteImpactHealth(prop, v)) {
        ++g_counts.refusedUnread;
        return Verdict::Refused;
    }
    ++g_counts.reportsTaken;
    const auto last = g_last.find(eid);
    if (!Moved(v, last == g_last.end() ? full : last->second, full)) return Verdict::Quiet;
    Remember(eid, v);
    return Verdict::Relay;
}

// CLIENT: the world changed under the session: the remembered figures and contexts are of the old world's elements.
void WorldReady() {
    g_last.clear();
    g_context.clear();
    g_noComponent.clear();
    g_dirty.clear();
    g_raised.clear();
}

const PF::Family kHealthFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::PropHealth),
    .name = "health",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .budget = {40.0f, 20.0f},   // a client's reports, charged by prop_act_state::OnReport: one is one prop's change
    .stateKind = kHealthKind,
    .read = &ReadHealth,
    .write = &WriteHealth,
    .valid = &ValidHealth,
    .aspect = true,
    .snapshotVisit = &SnapshotHealth,
    .acceptReport = &AcceptReport,
    .onWorldReady = &WorldReady,
};
const PF::Registrar kRegisterHealth(kHealthFamily);

// ---- the marks and the drain ----

// True when `eid` is marked after the call (it was, or is now).
bool MarkEid(uint32_t eid) {
    if (eid == 0 || !g_active) return false;
    if (g_dirty.size() >= kMaxMarks && g_dirty.find(eid) == g_dirty.end()) {
        ++g_counts.markDropped;
        if (First(kDroppedMark))
            UE_LOGW("prop_act_health: %zu props are marked and not drained yet -- the next mark is dropped (said once)", kMaxMarks);
        return false;
    }
    if (g_dirty.insert(eid).second) ++g_counts.marked;
    return true;
}

// A raise the HOST wrote (the tape's repair): the drain tells it to every client, the author of the prop included, because only the
// host raises a health and a client's own report of it would be refused. The prop's context moves with it, so a report the author
// sent before it heard of the raise is dropped by the host (MTA's sync time context, CStaticFunctionDefinitions.cpp:1822-1832 and
// CObjectSync.cpp:214). Off the host it is an ordinary mark.
void MarkRaise(uint32_t eid) {
    if (eid == 0 || !g_active) return;
    const bool host = IsHost();
    if (host) SetContext(eid, static_cast<uint8_t>(ContextOf(eid) + 1));
    if (MarkEid(eid) && host) g_raised.insert(eid);
}

// The component's own damage entries: the owner is the component's outer.
void PostComp(const sg::Call& c) { MarkEid(EidOf(R::OuterOf(c.object))); }

// A prop's own damage body (a dingus's fire, a grunt's physics damage).
void PostSelf(const sg::Call& c) { MarkEid(EidOf(c.object)); }

// The tape's verb repairs the prop it looks at: the tape's `prop` is the one whose health it wrote back.
void PostTape(const sg::Call& c) {
    static R::InstanceOffset s_prop(L"prop");
    const int32_t off = c.object ? s_prop.Of(c.object) : -1;
    void* target = nullptr;
    if (off >= 0) std::memcpy(&target, static_cast<const uint8_t*>(c.object) + off, sizeof(target));
    if (target && R::IsLive(target)) MarkRaise(EidOf(target));
}

// prop_C::loadData ends in physicsImpact->init(), which sets the health to its full figure. CLIENT: the health this copy last took
// goes back (the drill's red leaves it reset), and a row held for a copy that was not ready is tried again. HOST: a reset of a prop
// whose clients hold a lesser figure is a change to tell.
void PostLoad(const sg::Call& c) {
    if (!g_active) return;
    const uint32_t eid = EidOf(c.object);
    if (eid == 0) return;
    if (IsClient()) {
        PAS::Retry(c.object);
        const auto it = g_last.find(eid);
        if (it == g_last.end()) return;
        if (InitOrderOff()) {
            ++g_counts.rewritesSkipped;
            return;
        }
        if (F::WriteImpactHealth(c.object, it->second)) ++g_counts.rewrites;
    } else if (g_last.find(eid) != g_last.end()) {
        MarkEid(eid);
    }
}

struct WatchDef {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PostFn post;
};
constexpr WatchDef kWatches[] = {
    {&kRowImpact, kTagImpact, &PostComp},
    {&kRowFire, kTagFire, &PostComp},
    {&kRowDingus, kTagDingus, &PostSelf},
    {&kRowGrunt, kTagGrunt, &PostSelf},
    {&kRowTape, kTagTape, &PostTape},
    {&kRowLoad, kTagLoad, &PostLoad},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

// One marked prop, read once. A prop that is gone is skipped: what is kept of it goes at the death seam. The host reads the props it
// authors (a client's report is the truth of a prop that client authors), a client the props it authors. A host's own raise
// (`raised`) is read whoever authors the prop, and is told even when the figure did not move (a press of the tape on a prop at its
// full figure): its context moved, and the author's next report must carry it. A change whose send failed is not retried: the
// mark is spent and the next mark of the prop reads it again.
void DrainOne(uint32_t eid, bool raised) {
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    if (!prop) return;
    ++g_counts.drained;
    const bool host = IsHost();
    const bool clientAuthored = host && AuthorSlotOf(prop, eid) != 0;
    if (host ? clientAuthored && !raised : !coop::props::prop_damage_gate::AuthoredHere(prop)) {
        ++g_counts.notAuthor;
        return;
    }
    float h = 0.f, full = 0.f;
    if (!F::ReadImpactHealth(prop, h) || !F::ReadImpactMaxHealth(prop, full)) {
        if (First(kUnreadable)) UE_LOGW("prop_act_health: a prop's health does not read (eid %u; said once)", eid);
        return;
    }
    if (!std::isfinite(h)) return;
    const auto it = g_last.find(eid);
    if (!raised && !Moved(h, it == g_last.end() ? full : it->second, full)) return;
    if (Off()) {
        ++g_counts.suppressed;
        return;
    }
    if (host ? PAS::Changed(prop, kHealthKind) : PAS::Report(prop, kHealthKind)) {
        Remember(eid, h);
        ++(host ? g_counts.told : g_counts.reported);
        if (clientAuthored) {
            ++g_counts.toldAuthored;
            if (First(kRaiseAuthored))
                UE_LOGI("prop_act_health: HOST a raise of a prop a client authors is told to every client, the author included (eid %u, "
                        "health %.1f of %.1f; counted, said once)", eid, h, full);
        }
    }
}

// CLIENT: a copy whose held row waited for its physicsImpact is written the row once the component reads. Only the copies a write
// failed on are looked at (a set that is empty in the steady state); a copy that is gone leaves it.
void RetryNoComponent() {
    if (g_noComponent.empty() || !IsClient()) return;
    g_retry.assign(g_noComponent.begin(), g_noComponent.end());
    for (const uint32_t eid : g_retry) {
        void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
        float h = 0.f;
        if (!prop) {
            g_noComponent.erase(eid);
        } else if (F::ReadImpactHealth(prop, h)) {
            g_noComponent.erase(eid);
            PAS::Retry(prop);
            ++g_counts.heldRetried;
        }
    }
}

void Drain() {
    if (g_dirty.empty()) return;
    g_work.assign(g_dirty.begin(), g_dirty.end());
    g_dirty.clear();
    for (const uint32_t eid : g_work) DrainOne(eid, g_raised.erase(eid) != 0);
}

// ---- an element's end ----

// A prop element's end of play (a destroy or a stream-out): what this peer kept of the id goes, on every peer, because the host's
// element table hands the id to the next element it makes (a LIFO free list) and that prop's loadData would otherwise be given
// the dead one's figure, and its first report read against the dead one's context.
void OnPropEnd(const EL::death_seam::Death& death) {
    const uint32_t eid = static_cast<uint32_t>(death.eid);
    g_last.erase(eid);
    g_context.erase(eid);
    g_noComponent.erase(eid);
    PAS::ForgetElement(eid);
}

bool g_deathSubscribed = false;
int g_deathRetry = 0;

// The engine's own announcement of an element's end, so nothing is swept on a clock. A refused install is said once and retried on
// every 120th tick.
void SubscribeDeaths() {
    if (g_deathSubscribed) return;
    if (g_deathRetry > 0) {
        --g_deathRetry;
        return;
    }
    if (EL::death_seam::Install()) {
        EL::death_seam::Subscribe(EL::ElementType::Prop, &OnPropEnd);
        g_deathSubscribed = true;
        return;
    }
    if (First(kDeathSeam)) UE_LOGW("prop_act_health: the death seam did not install -- a dead prop's remembered health stays (retried)");
    g_deathRetry = 120;
}

}  // namespace

Counts Read() { return g_counts; }

void MarkProp(void* prop) { MarkRaise(EidOf(prop)); }

void Install(N::Session* session) {
    g_session = session;
    if (g_registered) return;
    g_registered = true;
    g_dirty.reserve(256);
    g_work.reserve(256);
    for (const WatchDef& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, nullptr, w.post)) {
            ++g_refused;
            UE_LOGE("prop_act_health: the script-body gate refused the watch on %ls::%ls -- that writer's health change is not carried",
                    w.row->Class() ? w.row->Class() : L"*", w.row->Name());
        }
}

void Tick() {
    if (!g_registered) return;
    SubscribeDeaths();
    g_active = (IsHost() || IsClient()) && g_session->connected();
    if (!g_settled) {
        sg::ResolvePendingNames();
        int live = 0, settled = 0;
        for (const WatchDef& w : kWatches) {
            if (sg::NameWatchLive(*w.row, w.tag)) ++live;
            if (sg::NameWatchSettled(*w.row, w.tag)) ++settled;
        }
        // A refused watch is settled dead: it has no table entry, so it is neither live nor settled there.
        if (live == kWatchCount) {
            g_settled = true;
            UE_LOGI("prop_act_health: the health watches are live (the component's impactDamage and fireDamage, a dingus's fireDamage, a "
                    "grunt's receivedPhyiscsDamage, the tape's left click, prop_C's loadData)");
        } else if (settled + g_refused == kWatchCount) {
            g_settled = true;
            UE_LOGE("prop_act_health: %d of %d health watches are dead and %d were refused -- that writer's change is not carried",
                    kWatchCount - live - g_refused, kWatchCount, g_refused);
        }
    }
    if (g_active) {
        RetryNoComponent();
        Drain();
    }
}

void OnDisconnect() {
    const Counts c = Read();
    if (c.marked || c.applied || c.snapshotRows || c.reportsTaken)
        UE_LOGI("prop_act_health: session end -- marked %u, drained %u, told %u (%u raises of a client's prop), reported %u (suppressed %u, "
                "not the author %u); applied %u (rewritten %u after a loadData, %u left reset, %u held rows written once the component "
                "was there); snapshot rows %u; reports taken %u "
                "(refused: author %u, raise %u, stale context %u, unread %u); marks dropped %u", c.marked, c.drained, c.told,
                c.toldAuthored, c.reported, c.suppressed, c.notAuthor, c.applied, c.rewrites, c.rewritesSkipped, c.heldRetried, c.snapshotRows,
                c.reportsTaken, c.refusedAuthor, c.refusedRaise, c.refusedStale, c.refusedUnread, c.markDropped);
    g_counts = Counts{};
    g_last.clear();
    g_context.clear();
    g_noComponent.clear();
    g_dirty.clear();
    g_raised.clear();
    for (bool& said : g_said) said = false;
    g_active = false;
}

}  // namespace coop::prop_act_health
