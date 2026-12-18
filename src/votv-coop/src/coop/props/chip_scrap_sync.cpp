// coop/props/chip_scrap_sync.cpp -- see coop/props/chip_scrap_sync.h.
//
// 0.9.0n. actorChipPile_C::turnIntoScrap picks a scrap row by its `chipType` (a food, a prop by name, or a ball),
// mints it at the pile, K2_DestroyActor's the pile and plays shovelDig_Cue with GameplayStatics::PlaySound2D (both
// exits of the body, actorChipPile.cpp:1579 and :1963). mainPlayer_C's shovel notify `dig` calls it on the
// actorChipPile_C its trace hit (mainPlayer.cpp:2323), and prop_rake_C's use calls it (prop_rake.cpp:168).
//
// The dig cue is the scooping player's own feedback: a 2D sound, heard by the machine that runs the body. The host runs
// a client's scoop, so it runs inside the sender's requester-feedback scope (coop/requester_feedback): the host's 2D
// play is refused there and sent to the asker, whose machine plays the cue as its own swing would have.
//
// The host's judge is the project's own: a per-sender IntentQueue at IntentBudget{4,4} that queues past the rate and
// refuses only past the cap, IntentTarget::Authorize for the sender's reach of the pile (the lane's reach, the pile's
// bounds and the pose-staleness pad, waiting for a puppet that has not taken a pose), and a hold on the requester-feedback
// seams until they stand, as coop/props/prop_pry_host and coop/world/woodchipper_sync do.

#include "coop/props/chip_scrap_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's three red arms
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::chip_scrap_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace OI = ue_wrap::object_index;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowTurnIntoScrap, "chip_scrap_sync", L"actorChipPile_C", L"turnIntoScrap", Declared);

constexpr const wchar_t* kPileClass = L"actorChipPile_C";
constexpr const wchar_t* kShovelClass = L"prop_shovel_C";
constexpr const wchar_t* kRakeClass = L"prop_rake_C";
constexpr int kTag = 0x43485053;          // 'CHPS'

// The lane's reach: mainPlayer.armLength (200, mainPlayer.cpp:33), the length of the trace both tools dig along. The
// authority adds the pile's bounds and its 600 uu allowance for a puppet's pose lagging its sender.
constexpr float kScoopReachUU = 200.f;
constexpr float kPlaceCm = 150.f;         // the asked place to a pile with no element
// A scoop is a swing of a second or so, so an honest sender's rate is a few a second at the most: the bound is only
// felt by a stalled or flooding client, and past it an ask waits in the queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kMaxPending   = 8;
constexpr uint64_t kRefusalSayMs = 10000;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchedTried = false;
Counts g_counts;

// The pile drill's reds (developer knobs, off): the host refuses every ask; the client lets its own scoop run; the host
// runs the body outside the asker's feedback scope.
bool HostRefuseOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::chip_scrap_host_refuse);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::chip_scrap_gate_off);
    return s;
}
bool ScopeOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::chip_scrap_scope_off);
    return s;
}

// The drill's host reds, one per judged check (a developer knob, off): the named check is skipped, so the forged ask it
// refuses runs.
enum class JudgeOff : uint8_t { None, Tool, Gone, Reach };
JudgeOff JudgeOffOf() {
    static const JudgeOff j = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::chip_scrap_judge_off);
        return v == "tool" ? JudgeOff::Tool : v == "gone" ? JudgeOff::Gone : v == "reach" ? JudgeOff::Reach : JudgeOff::None;
    }();
    return j;
}

// A refusal the asker is answered for: an act it could not know was refused. Not for a sender that is not in the world,
// is dead, or floods.
bool Answered(Why w) {
    return w == Why::NoPile || w == Why::OutOfReach || w == Why::NoTarget || w == Why::NoTool || w == Why::DevRefuse ||
           w == Why::NotRun;
}

// One sender: its queued asks with their bucket, and the latches that clear with its occupant.
struct Slot {
    N::IntentQueue<N::ChipScrapAskPayload> queue;
    uint64_t nextSayMs = 0;   // a refusal is said once per kRefusalSayMs
    bool     waitSaid  = false;   // a wait for the body or the feedback seams, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->role() == N::Role::Client;
}

// [dev red] chipscrap_drill=kind_exact: the lane takes the base class alone, as before its subclasses. kind_all: it takes
// every subclass, as the adopted walk did. Read once.
enum class KindRed : uint8_t { None, Exact, All };
KindRed KindRedOf() {
    static const KindRed k = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::chipscrap_drill);
        return v == "kind_exact" ? KindRed::Exact : v == "kind_all" ? KindRed::All : KindRed::None;
    }();
    return k;
}

// Whether `cls` is the chip pile class, or a subclass that adds no behaviour of its own. A subclass that declares the
// engine's BeginPlay or Tick runs a graph the base does not: actorChipPile_erie_C waits 5 s, plays a restore timeline, then
// destroys itself and spawns a dingus; actorChipPile_wetConcrete_C counts dryTimer to 120 s, then destroys itself and spawns
// a stone. Such a pile is its own thing and a place-only scoop ask must not take it. actorChipPile_leaves_C declares
// nothing but its fields (chipType, pile, clump), so it is the base's pile. None of the three declares turnIntoScrap.
bool IsPileClass(void* cls, void* base) {
    if (!cls || !base) return false;
    if (cls == base) return true;
    const KindRed red = KindRedOf();
    if (red == KindRed::Exact || !R::IsDescendantOfAny(cls, &base, 1, 8)) return false;
    if (red == KindRed::All) return true;
    for (const wchar_t* event : {L"ReceiveBeginPlay", L"ReceiveTick"}) {
        void* declarer = nullptr;
        R::FindDispatchFunction(cls, event, &declarer);
        if (declarer && !R::IsDescendantOfAny(base, &declarer, 1, 8)) return false;   // declared below the base: its own graph
    }
    return true;
}

bool IsPile(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    return IsPileClass(R::ClassOf(obj), OI::ClassByName(kPileClass));
}

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

// A refusal: counted, said once per slot per kRefusalSayMs, and answered to the asker where it could not know.
void Refuse(N::Session& s, uint8_t slot, uint32_t eid, Why why) {
    ++g_counts.refused;
    ++g_counts.refusedBy[static_cast<int>(why)];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("chip_scrap: slot %u's scoop of eid=%u refused -- %s (#%u this session)", static_cast<unsigned>(slot), eid,
                WhyName(why), g_counts.refused);
    }
    if (Answered(why)) RF::Deny(s, slot);
}

// CLIENT: the scoop is the host's to run.
sg::Verdict OnScrapPre(const sg::Call& call) {
    if (call.tag != kTag || !IsClient() || !call.object) return sg::Verdict::Run;
    if (GateOff()) {
        UE_LOGI("chip_scrap: chip_scrap_gate_off -- this client's scoop runs on its own copy");
        return sg::Verdict::Run;
    }
    N::Session* const s = g_session.load(std::memory_order_acquire);
    N::ChipScrapAskPayload p{};
    p.elementId = static_cast<uint32_t>(EL::Registry::Get().EidForActor(call.object));   // kInvalidId for a pile with none
    ue_wrap::FVector at{};
    E::TryGetActorLocation(call.object, at);
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::ChipScrapAsk, &p, sizeof(p));
    ++g_counts.asked;
    UE_LOGI("chip_scrap: this client scooped the trash pile eid=%u at (%.0f,%.0f,%.0f) -- asked of the host (sent=%d)",
            p.elementId, at.X, at.Y, at.Z, sent ? 1 : 0);
    return sg::Verdict::Cancel;
}

struct Nearest {
    ue_wrap::FVector at;
    void* best = nullptr;
    float bestD = 0.f;
};

void ConsiderPile(void* ctx, void* obj, int32_t) {
    Nearest& n = *static_cast<Nearest*>(ctx);
    ue_wrap::FVector q{};
    // The walk lists the pile classes only, each with its default object, which is no pile in the world.
    if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, q)) return;
    const float d = Dist2(q, n.at);
    if (d < n.bestD) {
        n.bestD = d;
        n.best = obj;
    }
}

// HOST: the pile the ask names. An ask that names an element gets that element's live pile or none: a pile the host has
// already scooped, or that became a clump, is gone, and a neighbour is never put in its place (MTA's element that does
// not resolve is a failed attempt, CGame.cpp:3038-3045). Only an ask with no element (a pile the client holds that has
// none) is found by place: the nearest pile within kPlaceCm, over every live pile of the pile classes (IsPileClass; one
// walk of those classes per such ask, which the budget holds to a few a second, never per tick).
void* Resolve(const N::ChipScrapAskPayload& p) {
    if (p.elementId != EL::kInvalidId) {
        void* const a = EL::LiveActorOfType(static_cast<EL::ElementId>(p.elementId), EL::ElementType::Prop);
        // The drill's red: a named pile that is gone is looked for by place, as an ask with no element is.
        if (IsPile(a) || JudgeOffOf() != JudgeOff::Gone) return IsPile(a) ? a : nullptr;
    }
    void* const base = OI::ClassByName(kPileClass);
    if (!base) return nullptr;
    OI::DrainAll();
    // The pile classes first (the instance walk does not run from inside the class walk), each judged once.
    struct Classes { void* base; std::vector<void*> list; } classes{base, {}};
    OI::ForEachClass([](void* c, void* cls, void*) {
        auto& k = *static_cast<Classes*>(c);
        if (IsPileClass(cls, k.base)) k.list.push_back(cls);
    }, &classes);
    Nearest n;
    n.at = ue_wrap::FVector{p.x, p.y, p.z};
    n.bestD = kPlaceCm * kPlaceCm;
    for (void* cls : classes.list) OI::ForEachInstance(cls, &ConsiderPile, &n);
    return n.best;
}

// False keeps the ask at its sender's queue head: the host has no body for the sender yet (its first pose has not
// arrived) or the requester-feedback seams are still settling, and the ask waits rather than being lost. Everything else
// is run or refused, and consumed.
bool Execute(N::Session& s, const N::ChipScrapAskPayload& p, uint8_t slot) {
    if (!s.IsSlotWorldReady(slot)) {
        Refuse(s, slot, p.elementId, Why::NotWorldReady);
        return true;
    }
    Slot& sl = g_slots[slot];
    // A puppet with no actor yet is a pose wait, as a body that has taken no pose is: a joiner's first scoop between its
    // world-ready edge and its puppet's spawn finishing is held, not refused as dead.
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(slot);
    if (life == coop::players::PuppetLife::None) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("chip_scrap: slot %u's scoop waits: the host has no puppet for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (life == coop::players::PuppetLife::Dead) {
        Refuse(s, slot, p.elementId, Why::Dead);
        return true;
    }
    if (RF::Refused()) {
        Refuse(s, slot, p.elementId, Why::SeamsRefused);
        return true;
    }
    if (!RF::Ready()) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("chip_scrap: slot %u's scoop waits: the requester-feedback seams are not up yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    // The body is asked for before the pile is looked for, so a place-only ask's class walk is not made again each tick of
    // a wait for the sender's first pose.
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(s, slot, kScoopReachUU);
    if (!target.HasBody()) {
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("chip_scrap: slot %u's scoop waits: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    void* const pile = Resolve(p);
    if (!pile) {
        Refuse(s, slot, p.elementId, Why::NoPile);
        return true;
    }
    const EL::IntentSubject subject = target.Authorize(pile);
    if (!subject && JudgeOffOf() != JudgeOff::Reach) {
        Refuse(s, slot, p.elementId, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach);
        return true;
    }
    // The hold the sender announced ahead of the ask on the one ordered lane is applied first, so the ask is judged
    // against the hand it was sent from (prop_pry_host's order).
    coop::hand_item::ApplyOwedNow(s, slot);
    if (JudgeOffOf() != JudgeOff::Tool && !coop::hand_item::HeldClassIsA(slot, kShovelClass) &&
        !coop::hand_item::HeldClassIsA(slot, kRakeClass)) {
        Refuse(s, slot, p.elementId, Why::NoTool);
        return true;
    }
    if (HostRefuseOn()) {
        Refuse(s, slot, p.elementId, Why::DevRefuse);
        return true;
    }
    ue_wrap::ParamFrame pf(R::FindDispatchFunction(R::ClassOf(pile), L"turnIntoScrap", nullptr));
    bool ran = false;
    if (ScopeOff()) {
        UE_LOGI("chip_scrap: chip_scrap_scope_off -- slot %u's scoop runs outside its feedback scope", static_cast<unsigned>(slot));
        ran = pf.valid() && ue_wrap::Call(pile, pf);
    } else {
        RF::Scope feedback(slot, 0);
        ran = pf.valid() && ue_wrap::Call(pile, pf);
    }
    if (!ran) {
        Refuse(s, slot, p.elementId, Why::NotRun);
        return true;
    }
    ++g_counts.ran;
    UE_LOGI("chip_scrap: slot %u scooped the trash pile eid=%u -- the host's turnIntoScrap ran=1", static_cast<unsigned>(slot),
            p.elementId);
    return true;
}

}  // namespace

const char* WhyName(Why w) {
    switch (w) {
    case Why::BadPlace:      return "a place that is not a number";
    case Why::QueueFull:     return "the sender's queue is full";
    case Why::NotWorldReady: return "the sender's world is not ready";
    case Why::Dead:          return "the sender is dead";
    case Why::SeamsRefused:  return "the requester-feedback seams are refused, so its dig sound has no way to it";
    case Why::NoPile:        return "no live trash pile answers to the ask";
    case Why::OutOfReach:    return "the pile is out of the sender's reach";
    case Why::NoTarget:      return "the pile's place does not read, so its reach cannot be measured";
    case Why::NoTool:        return "the sender's hand holds no shovel or rake";
    case Why::DevRefuse:     return "chip_scrap_host_refuse";
    case Why::NotRun:        return "the pile's turnIntoScrap did not run";
    case Why::kCount:        break;
    }
    return "?";
}

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchedTried) return;
    g_watchedTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowTurnIntoScrap, kTag, &OnScrapPre, nullptr))
        UE_LOGI("chip_scrap: a trash pile's scoop (turnIntoScrap) is watched");
    else
        UE_LOGE("chip_scrap_sync: the watch on %ls::%ls was refused", (kRowTurnIntoScrap).Class(), (kRowTurnIntoScrap).Name());
}

void* DebugResolvePlace(float x, float y, float z) {
    UE_ASSERT_GAME_THREAD("chip_scrap_sync::DebugResolvePlace");
    N::ChipScrapAskPayload p{};
    p.elementId = EL::kInvalidId;
    p.x = x;
    p.y = y;
    p.z = z;
    return Resolve(p);
}

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (s->role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::ChipScrapAskPayload& p) {
            if (!Execute(*s, p, slot)) return N::Served::Wait;   // a wait runs nothing: no token spent
            sl.waitSaid = false;   // a consumed ask ends the wait's streak
            return N::Served::Done;
        });
    }
}

void OnAsk(uint8_t slot, const N::ChipScrapAskPayload& p) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || slot < 1 || slot >= N::kMaxPeers) return;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        Refuse(*s, slot, p.elementId, Why::BadPlace);
        return;
    }
    N::ChipScrapAskPayload copy = p;
    if (!g_slots[slot].queue.Push(std::move(copy), kMaxPending)) Refuse(*s, slot, p.elementId, Why::QueueFull);
}

Counts GetCounts() { return g_counts; }

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::chip_scrap_sync
