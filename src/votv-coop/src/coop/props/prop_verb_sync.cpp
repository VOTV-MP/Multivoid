// coop/props/prop_verb_sync.cpp -- see coop/props/prop_verb_sync.h. The core: the families are in prop_verb_*.cpp.
//
// The judge is the project's own, as coop/props/butter_churn_sync and coop/props/prop_switch_sync: a per-sender
// IntentQueue, IntentTarget for the reach, a hold on the sender's body, and the use_deny cue for a refusal the asker could
// not foresee. A two-phase verb's reservation is the churn's: one a prop, ended by its holder's answer or its leaving; the
// answer is the client's word, as MTA's vehicle enter request and notify are (CGame.cpp:3079-3449), and the item it hands
// over is spent through the hand lane's record (coop/player/hand_spend).

#include "coop/props/prop_verb_sync.h"

#include "prop_verb_internal.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/object_index.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace coop::prop_verb_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;
using internal::Family;

// The use trace's length (mainPlayer's armLength, 200 by default); the authority adds the prop's bounds and its allowance
// for a puppet's pose lagging its sender.
constexpr float kReachUU = 200.f;
// A TV remote's press: the whole map.
constexpr float kRemoteReachUU = 1.0e7f;
// A verb is a press, not a held key: four a second at most, and a few more queued.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kMaxPending = 8;
constexpr uint64_t kRefusalSayMs = 10000;
constexpr uint64_t kBodyWaitMs = 10000;  // a head that waits longer for a body that has taken a pose is refused
constexpr size_t   kMaxHeld = 4096;      // the switch lane's bound
constexpr uint64_t kSweepMs = 250;      // a swept family's props are read four times a second

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;
Counts g_counts;
bool g_unaskedSaid = false;
uint64_t g_sweepAt = 0;

bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_verb_gate_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_verb_reach_off);
    return s;
}
bool GrantTwiceOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_verb_grant_twice);
    return s;
}
bool HolderOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_verb_holder_off);
    return s;
}

const Family* FamilyOf(void* prop, uint8_t& kind) {
    kind = 0;
    if (!prop || !R::IsLive(prop)) return nullptr;
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->kindOf && (kind = (*f)->kindOf(prop)) != 0) return *f;
    return nullptr;
}
const Family* FamilyOfVerb(uint8_t op) {
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->ownsVerb && (*f)->ownsVerb(op)) return *f;
    return nullptr;
}
const Family* FamilyOfAnswer(uint8_t op) {
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->ownsAnswer && (*f)->ownsAnswer(op)) return *f;
    return nullptr;
}
const Family* FamilyOfKind(uint8_t kind) {
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->ownsKind && (*f)->ownsKind(kind)) return *f;
    return nullptr;
}

void* PropOfEid(uint32_t eid) {
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    uint8_t kind = 0;
    return FamilyOf(prop, kind) ? prop : nullptr;
}

// `retry`: an answer's resend, which says nothing more than the first send did. `eid` 0 only for an op of no prop.
bool SendAsk(uint32_t eid, uint8_t op, bool retry = false, const uint8_t* arg = nullptr) {
    if (!g_session) return false;
    N::PropVerbAskPayload p{};
    p.eid = eid;
    p.op = op;
    if (arg) for (int i = 0; i < 3; ++i) p.arg[i] = arg[i];
    const bool ok = g_session->SendReliable(N::ReliableKind::PropVerbAsk, &p, sizeof(p));
    if (ok) ++g_counts.asked;
    if (!retry || ok) UE_LOGI("prop_verb: CLIENT asked the host op %u of prop eid %u (ok=%d)", op, eid, ok ? 1 : 0);
    return ok;
}

// CLIENT: an answer to a grant ends the host's reservation and nothing else does, so one that could not be sent waits
// here, a slot per prop, and goes out at the next tick that can send it.
std::map<uint32_t, uint8_t> g_pendingAnswer;
void SendAnswer(uint32_t eid, uint8_t op) {
    if (!SendAsk(eid, op)) g_pendingAnswer[eid] = op;
}

// ---- the host's reservations ----

struct Res {
    uint8_t slot;
    uint8_t grant;
    std::wstring heldClass;  // the class the grant's spend takes
};
std::map<uint32_t, Res> g_res;

// ---- the host's told states: a change goes out when it differs from what the clients were last told ----

std::map<uint32_t, uint64_t> g_told;
uint64_t Sig(const N::PropVerbStatePayload& p, const Family* fam) {
    return (static_cast<uint64_t>(p.kind) << 40) | (static_cast<uint64_t>(p.flags) << 32) |
           (fam && fam->flagsOnly ? 0u : static_cast<uint32_t>(p.value));
}

// ---- the host's judge ----

const char* WhyText(Why w) {
    switch (w) {
    case Why::NotWorldReady: return "the sender's world is not announced";
    case Why::QueueFull:     return "the sender's queue is full";
    case Why::BadOp:         return "an op the lane does not know";
    case Why::Dead:          return "the sender is dead";
    case Why::NoProp:        return "no live prop of a family answers to the element id";
    case Why::OutOfReach:    return "the prop is out of the sender's reach";
    case Why::NoTarget:      return "the prop's place does not read, so its reach cannot be measured";
    case Why::NotNow:        return "the prop's own state does not take the verb now";
    case Why::NoItem:        return "the sender's hand does not hold what the verb takes";
    case Why::Reserved:      return "a grant is already reserved on the prop";
    case Why::NotHolder:     return "the sender holds no reservation of that kind on the prop";
    case Why::kCount:        break;
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::PropVerbAskPayload> queue;
    uint64_t nextSayMs = 0;     // a refusal is said once per kRefusalSayMs
    bool     waitSaid = false;  // a wait for the body, said once a streak
    uint64_t waitSinceMs = 0;   // when the head began to wait for the body; 0 when it does not
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// False keeps the ask at its sender's queue head: the host has no body for the sender yet, so its reach cannot be
// measured, or a family's seam does not stand yet. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, uint8_t slot, const N::PropVerbAskPayload& p) {
    if (!s.IsSlotWorldReady(slot)) {
        internal::Refuse(s, slot, p.eid, Why::NotWorldReady, nullptr);
        return true;
    }
    const Family* const fam = FamilyOfVerb(p.op);
    if (!fam) {
        internal::Refuse(s, slot, p.eid, Why::BadOp, PropOfEid(p.eid));
        return true;
    }
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        internal::Refuse(s, slot, p.eid, Why::Dead, PropOfEid(p.eid));
        return true;
    }
    if (fam->targetless && fam->targetless(p.op)) return !fam->judge || fam->judge(s, slot, nullptr, p);
    // A TV remote in the sender's hand presses its linked prop from anywhere (its right use runs the prop's own action).
    const bool remote = coop::hand_item::HeldClassIs(slot, L"prop_tvremote_C");
    const float reach = remote ? kRemoteReachUU : fam->reachOf && fam->reachOf(p.op) > 0.f ? fam->reachOf(p.op) : kReachUU;
    const EL::IntentSubject subject = EL::IntentTarget::ForClientIntent(s, slot, reach)
                                          .Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (subject.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        const uint64_t now = N::NowMs();
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            sl.waitSinceMs = now;
            UE_LOGI("prop_verb: HOST slot %u's asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        if (now - sl.waitSinceMs < kBodyWaitMs) return false;
        sl.waitSinceMs = 0;
        internal::Refuse(s, slot, p.eid, Why::NoTarget, PropOfEid(p.eid));
        return true;
    }
    uint8_t kind = 0;
    void* const prop = FamilyOf(subject.actor, kind) == fam || (fam->targets && subject.actor && fam->targets(subject.actor, p.op))
                           ? subject.actor
                           : nullptr;
    if (!prop || subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
        subject.outcome == EL::IntentOutcome::WrongType) {
        internal::Refuse(s, slot, p.eid, Why::NoProp, nullptr);
        return true;
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        internal::Refuse(s, slot, p.eid, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach,
                         prop);
        return true;
    }
    return !fam->judge || fam->judge(s, slot, prop, p);
}

// ---- the client's held states ----

std::map<uint32_t, N::PropVerbStatePayload> g_held;
bool g_holdGrants = false;                      // [dev] the rig keeps grants unrun
std::vector<N::PropVerbStatePayload> g_kept;    // the grants it keeps, in arrival order
uint64_t g_heldDropSayMs = 0;

void Hold(const N::PropVerbStatePayload& p) {
    auto it = g_held.find(p.eid);
    if (it == g_held.end() && g_held.size() >= kMaxHeld) {
        ++g_counts.heldDropped;
        const uint64_t now = N::NowMs();
        if (now >= g_heldDropSayMs) {
            g_heldDropSayMs = now + kRefusalSayMs;
            UE_LOGW("prop_verb: CLIENT %zu states are held for copies not bound -- eid %u's is dropped (#%u this session)",
                    kMaxHeld, p.eid, g_counts.heldDropped);
        }
        return;
    }
    g_held[p.eid] = p;
}

// CLIENT: the host's state on its copy; a grant runs the copy's own body first and is answered. False when this copy is
// not bound or not live, or not of the state's kind.
bool TakeState(const N::PropVerbStatePayload& p) {
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    uint8_t kind = 0;
    const Family* const fam = FamilyOf(prop, kind);
    if (!fam || kind != p.kind) return false;
    if (p.granted && g_holdGrants) {
        ++g_counts.grantsHeld;
        g_kept.push_back(p);
        return true;
    }
    if (p.granted) {
        ++g_counts.grantsRun;
        const uint8_t answer = fam->runGrant ? fam->runGrant(prop, p.granted) : (fam->answerNot ? fam->answerNot(p.granted) : 0);
        if (answer) SendAnswer(p.eid, answer);
    }
    internal::ApplyScope applying(prop);
    if (fam->write) fam->write(prop, p, p.join != 0);
    return true;
}

// ---- the families' props: each class of each family and its subclasses, from the object index ----

// The concrete classes under the families' classes (all, or the swept families' alone), found again when the index's
// class set moves: asking for each class's instances walked every listed class, a pass of 40 classes four times a second
// (about 6 ms each on a lived-in save).
struct ClassSet {
    uint64_t version = ~0ull;
    std::vector<void*> bases;
    std::vector<void*> classes;
};
ClassSet g_all, g_swept;

const std::vector<void*>& ClassesOf(bool sweptOnly) {
    ClassSet& set = sweptOnly ? g_swept : g_all;
    std::vector<void*> bases;
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->classes && (!sweptOnly || (*f)->swept))
            for (const wchar_t* const* cls = (*f)->classes; *cls; ++cls) bases.push_back(ue_wrap::object_index::ClassByName(*cls));
    if (set.version == ue_wrap::object_index::ClassSetVersion() && bases == set.bases) return set.classes;
    set.version = ue_wrap::object_index::ClassSetVersion();
    set.bases = std::move(bases);
    set.classes.clear();
    ue_wrap::object_index::ForEachClass(
        [](void* ctx, void* cls, void*) {
            ClassSet& out = *static_cast<ClassSet*>(ctx);
            int hops = 0;
            for (void* c = cls; c && hops < 16; c = R::SuperStructOf(c), ++hops)
                for (void* b : out.bases)
                    if (b && c == b) {
                        out.classes.push_back(cls);
                        return;
                    }
        },
        &set);
    return set.classes;
}

// The live props of the families (all, or the swept ones), each with an element id; none while the index is not seeded.
std::vector<void*>& FamilyProps(bool sweptOnly) {
    static std::vector<void*> found;
    found.clear();
    if (!ue_wrap::object_index::IsSeeded()) return found;
    for (void* cls : ClassesOf(sweptOnly))
        ue_wrap::object_index::ForEachInstance(
            cls, [](void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &found);
    size_t n = 0;
    for (void* o : found)
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__") && internal::EidOf(o)) found[n++] = o;
    found.resize(n);
    return found;
}

// HOST: the swept families' props read and a change sent (Changed), four times a second.
void Sweep() {
    if (!internal::IsHost() || !g_session->connected()) return;
    const uint64_t now = N::NowMs();
    if (now < g_sweepAt) return;
    g_sweepAt = now + kSweepMs;
    for (void* prop : FamilyProps(true)) {
        // A prop's first reading is only noted: every peer loaded the same prop, and a joiner has the snapshot.
        uint8_t kind = 0;
        const Family* const fam = FamilyOf(prop, kind);
        N::PropVerbStatePayload p{};
        p.eid = internal::EidOf(prop);
        p.kind = kind;
        if (!fam || !fam->read || !fam->read(prop, p)) continue;
        if (g_told.emplace(p.eid, Sig(p, fam)).second) continue;
        internal::Changed(prop);
    }
}

}  // namespace

// ---- the helpers the families use ----

namespace internal {

const Family* const* Families() {
    static const Family* const kAll[] = {&kChestHive, &kWaspNest, &kArirCrate, &kLampRune, &kObelisk, &kDuckLlama, &kArgmArgemArirPot, &kKnifeAltars, &kPizzaSlice, &kSpatula, &kScubaMask, &kVidcamTripod, &kBrickStackRoll, &kBananaFoodBox, &kCompostBucket, &kVargTio, &kCopperWire, &kBalloonGoose, &kDirtyJar, &kSafeArg2Takes, &kLambertClock, &kIgpBoar, &kSoftPhysgun, &kGasTank, &kCookinator, &kYogurtKeys, &kZerogDisint, &kDiscBox, &kBunnyEgg, nullptr};
    return kAll;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void* Applying() { return g_applying; }
ApplyScope::ApplyScope(void* prop) : outer(g_applying) { g_applying = prop; }
ApplyScope::~ApplyScope() { g_applying = outer; }

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

bool AskOrRun(void* prop, uint8_t op) {
    if (GateOff()) {
        if (++g_counts.gateRan == 1) UE_LOGI("prop_verb: CLIENT prop_verb_gate_off -- op %u runs on this copy (#1 this session)", op);
        return false;
    }
    const uint32_t eid = EidOf(prop);
    if (eid && SendAsk(eid, op)) return true;
    if (!g_unaskedSaid) {
        g_unaskedSaid = true;
        if (!eid) UE_LOGW("prop_verb: CLIENT the prop has no element id yet -- the verb runs on this copy alone (said once)");
        else UE_LOGW("prop_verb: CLIENT the ask for prop eid %u could not be sent -- the verb runs on this copy alone (said once)", eid);
    }
    return false;
}

void Refuse(N::Session& s, uint8_t slot, uint32_t eid, Why why, void* prop) {
    ++g_counts.refused;
    ++g_counts.refusedBy[static_cast<int>(why)];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("prop_verb: HOST slot %u's ask of eid %u refused -- %s (#%u this session)", static_cast<unsigned>(slot), eid,
                WhyText(why), g_counts.refused);
    }
    const bool answered = prop && why != Why::NotWorldReady && why != Why::QueueFull && why != Why::NoProp;
    if (answered && SendState(prop, slot, 0, true)) ++g_counts.answered;
    const bool cue = why == Why::OutOfReach || why == Why::NoTarget || why == Why::NotNow || why == Why::NoItem ||
                     why == Why::Reserved || why == Why::NotHolder;
    if (cue) {
        ++g_counts.cues;
        RF::Deny(s, slot);
    }
}

bool Reserved(uint32_t eid) { return g_res.find(eid) != g_res.end(); }

void Grant(N::Session& s, uint8_t slot, void* prop, uint8_t grant, const std::wstring& heldClass) {
    const uint32_t eid = EidOf(prop);
    if (!GrantTwiceOn() && Reserved(eid)) {
        Refuse(s, slot, eid, Why::Reserved, prop);
        return;
    }
    g_res[eid] = Res{slot, grant, heldClass};
    ++g_counts.granted;
    UE_LOGI("prop_verb: HOST slot %u's verb on prop eid %u is reserved and granted (grant %u)", static_cast<unsigned>(slot),
            eid, grant);
    SendState(prop, slot, grant, false);
}

bool SendState(void* prop, int slot, uint8_t granted, bool quiet, bool join) {
    if (!g_session || !g_session->connected()) return false;
    uint8_t kind = 0;
    const Family* const fam = FamilyOf(prop, kind);
    N::PropVerbStatePayload p{};
    p.eid = EidOf(prop);
    p.kind = kind;
    if (!fam || !p.eid || !fam->read || !fam->read(prop, p)) return false;
    p.granted = granted;
    p.join = join ? 1 : 0;
    const bool ok = slot >= 0
                        ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::PropVerbState, &p, sizeof(p))
                        : g_session->SendReliable(N::ReliableKind::PropVerbState, &p, sizeof(p));
    if (slot < 0 && ok) {
        g_told[p.eid] = Sig(p, fam);
        ++g_counts.changes;
    }
    if (!quiet || !ok)
        UE_LOGI("prop_verb: HOST prop eid %u (kind %u): flags %u value %d%hs -- sent to %hs (ok=%d)", p.eid, p.kind, p.flags,
                p.value, granted ? ", a grant" : "", slot >= 0 ? "one slot" : "every client", ok ? 1 : 0);
    return ok;
}

void Changed(void* prop) {
    if (!IsHost() || !g_session->connected()) return;
    uint8_t kind = 0;
    const Family* const fam = FamilyOf(prop, kind);
    N::PropVerbStatePayload p{};
    p.eid = EidOf(prop);
    p.kind = kind;
    if (!fam || !p.eid || !fam->read || !fam->read(prop, p)) return;
    const auto it = g_told.find(p.eid);
    if (it != g_told.end() && it->second == Sig(p, fam)) return;
    SendState(prop, -1, 0, false);
}

std::wstring HeldItem(N::Session& s, uint8_t slot) {
    coop::hand_item::ApplyOwedNow(s, slot);
    return coop::hand_item::HeldItem(slot);
}
std::wstring HeldClass(uint8_t slot) { return coop::hand_item::HeldClass(slot); }

void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

void LocalDeny() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cue = RF::DenyCue();
    if (me && cue) E::PlaySound2D(me, cue, 1.f, 1.f, 0.f, true);
}

Counts& CountsRef() { return g_counts; }

bool Live() { return IsClient() && g_session->connected(); }

N::Session* LaneSession() { return g_session; }

bool Ask(void* prop, uint8_t op, uint8_t a0, uint8_t a1, uint8_t a2) {
    const uint32_t eid = prop ? EidOf(prop) : 0u;
    if (prop && !eid) return false;
    const uint8_t arg[3] = {a0, a1, a2};
    return SendAsk(eid, op, false, arg);
}

}  // namespace internal

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_held.size());
    return c;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    for (const Family* const* f = internal::Families(); *f; ++f) {
        if ((*f)->declareFields) (*f)->declareFields();
        if ((*f)->install) (*f)->install();
    }
}

void Tick() {
    if (g_watched && !g_settled) {
        bool all = true;
        for (const Family* const* f = internal::Families(); *f; ++f) all = (!(*f)->settle || (*f)->settle()) && all;
        g_settled = all;
    }
    if (g_session && g_session->running()) {
        const uint64_t now = N::NowMs();
        for (const Family* const* f = internal::Families(); *f; ++f)
            if ((*f)->tick) (*f)->tick(now);
    }
    if (internal::IsClient() && !g_pendingAnswer.empty()) {
        for (auto it = g_pendingAnswer.begin(); it != g_pendingAnswer.end();)
            it = SendAsk(it->first, it->second, true) ? g_pendingAnswer.erase(it) : std::next(it);
    }
    if (!internal::IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::PropVerbAskPayload& p) {
            if (!Execute(*g_session, slot, p)) return N::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
    Sweep();
}

void SendJoinSnapshotForSlot(int slot) {
    if (!internal::IsHost() || slot <= 0) return;
    int sent = 0;
    for (void* prop : FamilyProps(false))
        if (internal::SendState(prop, slot, 0, true, true)) ++sent;
    if (sent) UE_LOGI("prop_verb: HOST sent %d props to joining slot %d", sent, slot);
}

void OnAsk(int senderSlot, const N::PropVerbAskPayload& p) {
    if (!internal::IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (const Family* const fam = FamilyOfAnswer(p.op)) {
        // A holder's answer, taken at the receive edge and never queued: a queue behind a flood would hold the reservation.
        void* const prop = PropOfEid(p.eid);
        if (!g_session->IsSlotWorldReady(slot)) {
            internal::Refuse(*g_session, slot, p.eid, Why::NotWorldReady, nullptr);
            return;
        }
        if (!prop) {
            g_res.erase(p.eid);  // an answer for a prop that is gone ends its reservation
            internal::Refuse(*g_session, slot, p.eid, Why::NoProp, nullptr);
            return;
        }
        const auto it = g_res.find(p.eid);
        const bool holder = it != g_res.end() && it->second.slot == slot &&
                            ((fam->answerDone && fam->answerDone(it->second.grant) == p.op) ||
                             (fam->answerNot && fam->answerNot(it->second.grant) == p.op));
        if (!holder && !HolderOff()) {
            internal::Refuse(*g_session, slot, p.eid, Why::NotHolder, prop);
            return;
        }
        std::wstring heldClass;
        uint8_t grant = 0;
        if (it != g_res.end()) {
            heldClass = it->second.heldClass;
            grant = it->second.grant;
            g_res.erase(it);
        }
        if (grant && fam->answerNot && fam->answerNot(grant) == p.op) {
            ++g_counts.released;
            UE_LOGI("prop_verb: HOST slot %u's grant on prop eid %u did not run -- the reservation is released",
                    static_cast<unsigned>(slot), p.eid);
            internal::SendState(prop, slot, 0, true);
            return;
        }
        if (fam->answer) fam->answer(*g_session, slot, prop, p.op, heldClass);
        return;
    }
    // A stream the family takes at the receive edge (a tripod's turns): judged now, or queued when it must wait.
    if (const Family* const fam = FamilyOfVerb(p.op); fam && fam->immediate && fam->immediate(p.op) && Execute(*g_session, slot, p))
        return;
    N::PropVerbAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending))
        internal::Refuse(*g_session, slot, p.eid, Why::QueueFull, nullptr);
}

bool WellFormed(const N::PropVerbStatePayload& p) {
    const Family* const fam = FamilyOfKind(p.kind);
    return fam && fam->valid && fam->valid(p);
}

void OnState(const N::PropVerbStatePayload& p) {
    if (!internal::IsClient()) return;
    ++g_counts.received;
    if (TakeState(p)) {
        g_held.erase(p.eid);  // a state taken is newer than any held for the prop
        return;
    }
    // A grant for a copy not bound or not live is answered at once with its release: the reservation holds the prop.
    if (p.granted) {
        for (const Family* const* f = internal::Families(); *f; ++f)
            if (const uint8_t no = (*f)->answerNot ? (*f)->answerNot(p.granted) : 0) {
                SendAnswer(p.eid, no);
                return;
            }
        return;
    }
    Hold(p);
}

void OnBound(uint32_t eid, void* actor) {
    if (!internal::IsClient() || !actor || g_held.empty()) return;
    const auto it = g_held.find(eid);
    if (it == g_held.end()) return;
    const N::PropVerbStatePayload h = it->second;
    g_held.erase(it);
    TakeState(h);
}

bool OnCue(const N::EventCuePayload& p) {
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->cue && (*f)->cue(p)) return true;
    return false;
}

void OnPeerLeft(uint8_t slot) {
    for (auto it = g_res.begin(); it != g_res.end();) {
        if (it->second.slot != slot) {
            ++it;
            continue;
        }
        UE_LOGI("prop_verb: HOST slot %u left holding prop eid %u's reservation -- released", static_cast<unsigned>(slot),
                it->first);
        it = g_res.erase(it);
    }
}

void OnClientWorldReady() {
    for (const Family* const* f = internal::Families(); *f; ++f)
        if ((*f)->reset) (*f)->reset();
    g_held.clear();
    g_kept.clear();
    g_holdGrants = false;
    g_pendingAnswer.clear();
    g_applying = nullptr;
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.ran || g_counts.granted || g_counts.refused || g_counts.received)
        UE_LOGI("prop_verb: session end -- asked %u, ran %u, granted %u (confirmed %u, released %u), changes %u, refused %u, "
                "received %u, refused here %u", g_counts.asked, g_counts.ran, g_counts.granted, g_counts.confirmed,
                g_counts.released, g_counts.changes, g_counts.refused, g_counts.received, g_counts.refusedHere);
    OnClientWorldReady();
    g_res.clear();
    g_told.clear();
    g_counts = Counts{};
    g_unaskedSaid = false;
    g_sweepAt = 0;
}

namespace dev {

bool Seed(void* prop, uint8_t flags, int32_t value) {
    uint8_t kind = 0;
    const Family* const fam = internal::IsHost() ? FamilyOf(prop, kind) : nullptr;
    if (!fam) return false;
    N::PropVerbStatePayload p{};
    p.kind = kind;
    p.flags = flags;
    p.value = value;
    if (fam->write) fam->write(prop, p, false);
    return internal::SendState(prop, -1, 0, false);
}

bool ForgeAsk(void* prop, uint8_t op) { return internal::IsClient() && PropOfEid(internal::EidOf(prop)) && SendAsk(internal::EidOf(prop), op); }

void HoldGrants(bool on) {
    g_holdGrants = on;
    if (on) return;
    std::vector<N::PropVerbStatePayload> kept;
    kept.swap(g_kept);
    for (const N::PropVerbStatePayload& p : kept)
        if (!TakeState(p)) UE_LOGW("prop_verb: CLIENT a kept grant for prop eid %u found no copy -- dropped", p.eid);
}

}  // namespace dev

}  // namespace coop::prop_verb_sync
