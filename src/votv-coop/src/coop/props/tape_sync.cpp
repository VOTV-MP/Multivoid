// coop/props/tape_sync.cpp -- see coop/props/tape_sync.h.
//
// 0.9.0n. prop_officetape_C: playerHoldPre keeps the holder in `player` and turns the tick on; ReceiveTick reads the
// holder's hitresult and keeps the prop it names in `prop` (and the prop health widget on it). playerHandUse_LMB with a
// `prop`: its physicsImpact's `health` equal to damageData's health -> the hint "The object is fine"; else health set to
// it, `uses` - 1, `audio` played, and at none or fewer K2_DestroyActor, else usesMessage. Without a `prop`, "No prop".
// The judge is the project's own (a per-sender IntentQueue, IntentTarget::Resolve), as coop/props/prop_switch_sync; the
// asker's copy is answered with the host's value of the prop, as MTA's server sends a refused change's value back
// (CGame.cpp:2715-2790, Packet_CustomData).

#include "coop/props/tape_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's reds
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
#include "coop/props/hand_verb_deny.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>

namespace coop::tape_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace HI = coop::hand_item;

UE_FACT_FN(kRowUse, "tape_sync", L"prop_officetape_C", L"playerHandUse_LMB", Declared);
constexpr int kTagUse = 0x54415001;  // 'TAP'

constexpr const wchar_t* kTapeClass = L"prop_officetape_C";
// The tape's trace is its holder's use trace (mainPlayer's hitresult), armLength 200; the authority adds the prop's bounds
// and its allowance for a puppet's pose lagging its sender.
constexpr float kReachUU = 200.f;
// A click is a click: a few a second at the most from an honest sender; past it an ask waits in its queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t kMaxPending = 8;
constexpr size_t kMaxAsked = 8;        // CLIENT: asks not yet answered
constexpr uint64_t kRefusalSayMs = 10000;

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;  // CLIENT: the tape whose click runs for the host's answer
uint32_t g_seq = 0;          // CLIENT: the last ask's number
dev::Counts g_counts;

// The drill's reds (developer knobs, off): the client's click runs on its own copy, unasked; the host answers the asker
// alone and sends no other client the result; the host does not measure the sender's reach of the prop.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::tape_ask_off);
    return s;
}
bool BroadcastOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::tape_broadcast_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::tape_reach_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsTape(void* obj) { return obj && R::IsLive(obj) && R::NameEquals(R::NameOf(R::ClassOf(obj)), kTapeClass); }

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = obj ? EL::Registry::Get().EidForActor(obj) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

R::InstanceOffset s_prop(L"prop"), s_audio(L"audio");
void** PropSlot(void* tape) {
    const int32_t off = tape ? s_prop.Of(tape) : -1;
    return off >= 0 ? reinterpret_cast<void**>(static_cast<char*>(tape) + off) : nullptr;
}

// A prop's health and its full, on its physics impact component.
struct Health {
    float* now = nullptr;
    float full = 0.f;
};
Health HealthOf(void* prop) {
    Health h;
    static R::InstanceOffset s_impact(L"physicsImpact");
    const int32_t io = prop && R::IsLive(prop) ? s_impact.Of(prop) : -1;
    void* const comp = io >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(prop) + io) : nullptr;
    if (!comp || !R::IsLive(comp)) return h;
    static void* s_cls = nullptr;
    static int32_t s_health = -1, s_data = -1, s_full = -1;
    void* const cls = R::ClassOf(comp);
    if (cls != s_cls) {
        s_cls = cls;
        s_health = R::FindPropertyOffset(cls, L"health");
        s_data = R::FindPropertyOffset(cls, L"damageData");
        void* const st = R::PropertyInnerStruct(cls, L"damageData");
        s_full = st ? R::FindPropertyOffsetByPrefix(st, L"health_") : -1;
        if (s_health < 0 || s_data < 0 || s_full < 0)
            UE_LOGE("tape_sync: the physics impact's health (%d) or damageData.health (%d+%d) did not resolve", s_health,
                    s_data, s_full);
    }
    if (s_health < 0 || s_data < 0 || s_full < 0) return h;
    h.now = reinterpret_cast<float*>(static_cast<char*>(comp) + s_health);
    std::memcpy(&h.full, static_cast<char*>(comp) + s_data + s_full, sizeof(float));
    return h;
}

// The tape's own sound, its `audio` component's Play: a repair made in another machine's hand, heard at that hand here.
void Sound(void* tape) {
    if (!IsTape(tape)) return;
    const int32_t off = s_audio.Of(tape);
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(tape) + off) : nullptr;
    if (!comp || !R::IsLive(comp)) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(comp), L"Play"));
    if (f.valid() && f.Set<float>(L"StartTime", 0.f)) ue_wrap::Call(comp, f);
}

void Send(int slot, uint32_t prop, uint32_t seq, float health, uint8_t result, uint8_t repairer, int skipSlot = -1) {
    N::TapeStatePayload p{};
    p.prop = prop;
    p.seq = seq;
    p.health = health;
    p.result = result;
    p.slot = repairer;
    if (slot >= 0) g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::TapeState, &p, sizeof(p));
    else g_session->SendReliable(N::ReliableKind::TapeState, &p, sizeof(p), skipSlot);
}

// ---- the client's click -------------------------------------------------------------------------------------------

// Asks not yet answered: the ask's number and the tape in the hand that asked it.
std::map<uint32_t, ue_wrap::CachedObjRef> g_asked;

// HOST: its own player's click, read before and after it runs.
struct Before {
    void* tape = nullptr;
    void* prop = nullptr;
    float health = 0.f;
};
Before g_before;

// CLIENT: a click on a prop the host names is the host's to judge. The tape is the hand's own (no element id): the host
// judges the hand by the hand lane's announce. HOST: its own player's click is read before it runs.
sg::Verdict OnUsePre(const sg::Call& c) {
    if (!c.object || c.object == g_applying) return sg::Verdict::Run;
    void* const* const propp = PropSlot(c.object);
    void* const prop = propp && *propp && R::IsLive(*propp) ? *propp : nullptr;
    if (IsHost()) {
        const Health h = HealthOf(prop);
        g_before = Before{c.object, prop, h.now ? *h.now : 0.f};
        return sg::Verdict::Run;
    }
    if (!IsClient()) return sg::Verdict::Run;
    N::TapeAskPayload p{};
    p.prop = EidOf(prop);
    if (!p.prop) return sg::Verdict::Run;  // no prop in view, or one the host does not name: the game's own hint
    if (AskOff()) {
        ++g_counts.ranLocal;
        UE_LOGI("tape_sync: CLIENT tape_ask_off -- the click on prop eid %u runs on this copy alone", p.prop);
        return sg::Verdict::Run;
    }
    p.seq = ++g_seq;
    if (p.seq == 0) p.seq = g_seq = 1;
    const bool ok = g_session->SendReliable(N::ReliableKind::TapeAsk, &p, sizeof(p));
    if (ok) {
        ++g_counts.asked;
        if (g_asked.size() >= kMaxAsked) g_asked.erase(g_asked.begin());  // the oldest is long past its answer
        g_asked[p.seq].Set(c.object);
    }
    UE_LOGI("tape_sync: CLIENT taped prop eid %u -- ask %u to the host (ok=%d)", p.prop, p.seq, ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// HOST: its own player's click ran: a repair goes to every client.
void OnUsePost(const sg::Call& c) {
    const Before b = g_before;
    g_before = Before{};
    if (!IsHost() || !c.object || c.object != b.tape || !b.prop || !g_session->connected()) return;
    const Health h = HealthOf(b.prop);
    const uint32_t eid = EidOf(b.prop);
    if (!h.now || !eid || b.health >= h.full || *h.now < h.full) return;  // no repair ran
    ++g_counts.ownMended;
    if (!BroadcastOff()) Send(-1, eid, 0, *h.now, N::kTapeMended, 0);
    UE_LOGI("tape_sync: HOST its own tape mended prop eid %u (%.1f -> %.1f) -- sent to every client", eid, b.health, *h.now);
}

// ---- the host's judge ---------------------------------------------------------------------------------------------

// The numbers are dev::Counts::lastWhy's.
enum class Why : uint8_t { Dead = 0, QueueFull = 1, NoProp = 2, NotHeld = 3, NoHealth = 4, OutOfReach = 5, NoTarget = 6 };

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:       return "the sender is dead";
    case Why::QueueFull:  return "the sender's queue is full";
    case Why::NoProp:     return "no live prop answers to the element id";
    case Why::NotHeld:    return "the sender's hand holds no tape";
    case Why::NoHealth:   return "the prop has no physics impact health";
    case Why::OutOfReach: return "the prop is out of the sender's reach";
    case Why::NoTarget:   return "the prop's place does not read, so its reach cannot be measured";
    }
    return "?";
}

struct Slot {
    N::IntentQueue<N::TapeAskPayload> queue;
    uint64_t nextSayMs = 0;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A refusal: counted, said once per slot per kRefusalSayMs, and answered with the host's health of the prop wherever it
// resolves, which puts the asker's copy back. The refusal cue for what the asker could not foresee.
void RefuseAsk(uint8_t slot, const N::TapeAskPayload& p, Why why) {
    ++g_counts.refused;
    g_counts.lastWhy = static_cast<uint8_t>(why);
    g_counts.lastRefusedProp = p.prop;
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("tape_sync: HOST slot %u's tape on prop eid %u refused -- %s (#%u this session)", static_cast<unsigned>(slot),
                p.prop, WhyName(why), g_counts.refused);
    }
    const Health h = HealthOf(EL::LiveActorOfType(static_cast<EL::ElementId>(p.prop), EL::ElementType::Prop));
    Send(slot, p.prop, p.seq, h.now ? *h.now : 0.f, N::kTapeRefused, slot);
    if (why == Why::NotHeld || why == Why::OutOfReach || why == Why::NoTarget || why == Why::NoHealth)
        coop::hand_verb_deny::Deny(*g_session, slot);
}

// False keeps the ask at its sender's queue head: the host has no body for the sender yet, so its reach cannot be
// measured. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, uint8_t slot, const N::TapeAskPayload& p) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        RefuseAsk(slot, p, Why::Dead);
        return true;
    }
    const EL::IntentSubject subject = EL::IntentTarget::ForClientIntent(s, slot, kReachUU)
                                          .Resolve(static_cast<EL::ElementId>(p.prop), EL::ElementType::Prop);
    if (subject.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("tape_sync: HOST slot %u's tape asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
        subject.outcome == EL::IntentOutcome::WrongType) {
        RefuseAsk(slot, p, Why::NoProp);
        return true;
    }
    if (!HI::HeldClassIsA(slot, kTapeClass)) {
        RefuseAsk(slot, p, Why::NotHeld);
        return true;
    }
    const Health h = HealthOf(subject.actor);
    if (!h.now) {
        RefuseAsk(slot, p, Why::NoHealth);
        return true;
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        RefuseAsk(slot, p, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach);
        return true;
    }
    if (*h.now >= h.full) {
        ++g_counts.fine;
        Send(slot, p.prop, p.seq, *h.now, N::kTapeFine, slot);
        UE_LOGI("tape_sync: HOST slot %u's tape on prop eid %u: the prop is at full (%.1f)", static_cast<unsigned>(slot),
                p.prop, h.full);
        return true;
    }
    const float was = *h.now;
    *h.now = h.full;
    ++g_counts.mended;
    Send(slot, p.prop, p.seq, h.full, N::kTapeMended, slot);
    if (!BroadcastOff()) Send(-1, p.prop, 0, h.full, N::kTapeMended, slot, slot);
    Sound(HI::MirrorActorForSlot(slot));
    UE_LOGI("tape_sync: HOST slot %u mended prop eid %u: health %.1f -> %.1f", static_cast<unsigned>(slot), p.prop, was,
            h.full);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowUse, kTagUse, &OnUsePre, &OnUsePost))
        UE_LOGE("tape_sync: the watch on the tape's use was refused -- a client's repair mends its own copy alone");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowUse, kTagUse)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowUse, kTagUse)) UE_LOGI("tape_sync: the watch on the tape's use is live");
            else UE_LOGE("tape_sync: the watch on the tape's use is not live -- a client's repair mends its own copy alone");
        }
    }
    if (!IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::TapeAskPayload& p) {
            if (!Execute(*g_session, slot, p)) return N::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
}

void OnAsk(int senderSlot, const N::TapeAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    N::TapeAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending))
        RefuseAsk(static_cast<uint8_t>(senderSlot), p, Why::QueueFull);
}

void OnState(const N::TapeStatePayload& p) {
    if (!IsClient()) return;
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(p.prop), EL::ElementType::Prop);
    const Health h = HealthOf(prop);
    if (p.seq == 0) {
        // Another player's repair, or the host's own: this copy takes the host's health, and the repairer's hand sounds.
        if (h.now) *h.now = p.health;
        ++g_counts.mendedHere;
        Sound(HI::MirrorActorForSlot(p.slot));
        UE_LOGI("tape_sync: CLIENT slot %u mended prop eid %u: health %.1f here (copy here %d)", p.slot, p.prop, p.health,
                h.now ? 1 : 0);
        return;
    }
    ++g_counts.answered;
    const auto it = g_asked.find(p.seq);
    void* const tape = it != g_asked.end() ? it->second.Get() : nullptr;
    if (it != g_asked.end()) g_asked.erase(it);
    void** const propp = PropSlot(IsTape(tape) ? tape : nullptr);
    if (p.result == N::kTapeRefused || !propp || !h.now) {
        if (h.now) *h.now = p.health;  // the host's health: a refused click leaves this copy as the host has it
        UE_LOGI("tape_sync: CLIENT ask %u on prop eid %u: %s, health %.1f here", p.seq, p.prop,
                p.result == N::kTapeRefused ? "refused by the host" : "its tape or prop is gone here", p.health);
        return;
    }
    // The click runs on this hand's tape as the host found the prop: at full the game's "fine", else one repair.
    *propp = prop;
    *h.now = p.result == N::kTapeMended ? (h.full > 1.f ? h.full - 1.f : 0.f) : h.full;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(tape), L"playerHandUse_LMB"));
    if (f.valid()) f.Set<void*>(L"player", me);
    g_applying = tape;
    const bool ran = f.valid() && ue_wrap::Call(tape, f);
    g_applying = nullptr;
    *h.now = p.health;
    if (p.result == N::kTapeMended) ++g_counts.mendedHere;
    UE_LOGI("tape_sync: CLIENT ask %u on prop eid %u: %s (ran=%d)", p.seq, p.prop,
            p.result == N::kTapeMended ? "mended by the host" : "at full on the host", ran ? 1 : 0);
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.mended || g_counts.answered || g_counts.refused)
        UE_LOGI("tape_sync: session end -- client asks %u, answers %u; host repairs %u, refusals %u", g_counts.asked,
                g_counts.answered, g_counts.mended, g_counts.refused);
    g_counts = dev::Counts{};
    g_asked.clear();
    g_applying = nullptr;
    g_before = Before{};
}

namespace dev {
Counts Read() { return g_counts; }
}  // namespace dev

}  // namespace coop::tape_sync
