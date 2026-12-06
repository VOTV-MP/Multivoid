// coop/world/bury/bury_use_client.cpp -- see coop/world/bury/bury_use_client.h.

#include "coop/world/bury/bury_use_client.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/props/remote_prop.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "coop/world/bury/bury_dig_client.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_use_wire.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_use.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

namespace coop::bury_use_client {
namespace {

namespace N  = coop::net;
namespace HC = coop::hand_carry;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace DU = ue_wrap::dirthole_use;

// The hole's own verb, and the bound event of its box overlap (dirthole.cpp:712, :730): a dirtball or a chipType 9 clump that overlaps the
// box ends the ball and the hole.
UE_FACT_FN(kRowUsed, "bury", L"dirthole_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowOverlap, "bury", L"dirthole_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int kTagUsed = 0x42525555;     // 'BRUU'
constexpr int kTagOverlap = 0x4252554F;  // 'BRUO'

constexpr size_t kPendingMax = 8;        // the asks whose answer may still come

// An open request. A use's entry holds the item it pledged and leaves with its own answer, or at bury_use_wire::kUseTtlMs, when the host
// has given up every hold of it; a granted fill is answered by nothing, so its entry leaves when its hole ends (the host's HoleGone), or
// with a refusal.
struct Pending {
    uint32_t id = 0;       // 0: the entry is free
    uint64_t sentMs = 0;   // a use's: when it was asked
    bool fill = false;
    bool carried = false;  // a use with a held dirtball: no item pledged, the ball is the host's and its end crosses by the prop lane
    uint32_t holeId = 0;   // a fill's hole
    ue_wrap::CachedObjRef ball;   // a fill's ball (one overlap of a ball and a hole asks once, while its request is open); a carried use's
    HC::Pledge pledge;     // a use's held item; empty for a fill
};

std::atomic<N::Session*> g_session{nullptr};
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[2] = {Reg::Pending, Reg::Pending};
bool g_liveSaid = false;
Pending g_pending[kPendingMax];
bool g_subscribed = false;
R::ParamOffset g_playerOff{L"player"};
R::ParamOffset g_otherOff{L"OtherActor"};
uint32_t g_uses = 0, g_fills = 0, g_notLocal = 0, g_emptyHand = 0, g_noCapture = 0, g_linkRefused = 0, g_noEid = 0, g_fillOff = 0;
uint32_t g_consumed = 0, g_refusedShown = 0, g_unknown = 0, g_inFlight = 0, g_tableFull = 0, g_pledgeGone = 0, g_ttlDropped = 0;
uint32_t g_carriedUses = 0, g_carriedNoEid = 0;
bool g_notLocalSaid = false, g_noCaptureSaid = false, g_noEidSaid = false, g_inFlightSaid = false, g_tableFullSaid = false;
bool g_carriedNoEidSaid = false;
AnswerHook g_answerHook = nullptr;   // the hostile drill's and the bury drill's
OverlapHook g_overlapHook = nullptr;   // the bury drill's fill_thrown arm
AskHook g_askHook = nullptr;   // the bury drill: the ids of the asks it caused

// The dev row of the bury drill's fill_thrown arm: a thrown ball's overlap asks the host nothing, resolved once.
bool FillAskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_fill_ask_off);
    return s;
}

bool OnClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Client;
}

void* ObjectParam(const sg::Call& call, R::ParamOffset& param) {
    const int32_t off = param.Of(call.function);
    if (off < 0 || !call.locals) return nullptr;
    void* p = nullptr;
    std::memcpy(&p, call.locals + off, sizeof(p));
    return p;
}

// The entry a new ask is held in: a free one, else a fill's (its loss costs a refusal's text and nothing else), never a use's: its pledge is
// the only way the host's Consumed destroys the item this client still holds. Null when every entry holds a use.
Pending* EntryForAsk() {
    for (Pending& p : g_pending)
        if (p.id == 0) return &p;
    for (Pending& p : g_pending)
        if (p.fill) return &p;
    return nullptr;
}

// The ask's entry refused for want of an entry: counted and said once.
void SayTableFull() {
    ++g_tableFull;
    if (g_tableFullSaid) return;
    g_tableFullSaid = true;
    UE_LOGW("bury: %zu uses of this client are still waiting for the host's word -- a new use or fill is not asked (counted, said once)", kPendingMax);
}

// A use's item pledged to an open request: the actor in the hand, which a second use must not ask for again (a carried use's is its ball).
const Pending* UseOf(void* held) {
    for (const Pending& p : g_pending)
        if (p.id != 0 && !p.fill && (p.carried ? p.ball.Is(held) : p.pledge.actor.Is(held))) return &p;
    return nullptr;
}

// One use sent as the lane sends it: the ask, then the record behind it on the ordered lane. The request id, or 0 when the link refused
// either (the host then holds an ask whose tail never completes, which it drops at its TTL).
uint32_t SendUseOf(uint32_t holeId, const ue_wrap::save_record::SaveRecord& record) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    const uint32_t id = coop::bury_dig_client::NextRequestId();
    N::BuryUseAskPayload p{};
    p.op = N::bury_ask_op::kUse;
    p.requestId = id;
    p.holeId = holeId;
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::BuryAsk, &p, sizeof(p)) &&
                      coop::bury_use_wire::Send(s, id, record);
    ++g_uses;
    if (!sent) ++g_linkRefused;
    return sent ? id : 0;
}

// One fill sent: the request id, or 0 when the link refused it.
uint32_t SendFillOf(uint32_t holeId, uint32_t eid) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    const uint32_t id = coop::bury_dig_client::NextRequestId();
    N::BuryFillAskPayload p{};
    p.op = N::bury_ask_op::kFill;
    p.requestId = id;
    p.holeId = holeId;
    p.ballEid = eid;
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::BuryAsk, &p, sizeof(p));
    ++g_fills;
    if (!sent) ++g_linkRefused;
    return sent ? id : 0;
}

// One use with a held dirtball sent: the request id, or 0 when the link refused it. No record follows: the host's own ball is the item.
uint32_t SendUseCarriedOf(uint32_t holeId, uint32_t eid) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    const uint32_t id = coop::bury_dig_client::NextRequestId();
    N::BuryUseCarriedAskPayload p{};
    p.op = N::bury_ask_op::kUseCarried;
    p.requestId = id;
    p.holeId = holeId;
    p.eid = eid;
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::BuryAsk, &p, sizeof(p));
    ++g_carriedUses;
    if (!sent) ++g_linkRefused;
    return sent ? id : 0;
}

// The use of a hole copy with a held dirtball, a host prop this client mirrors and holds by the game's own hold: the ask names the ball
// by its prop eid, and the host runs the hole's verb with its own ball in the puppet's hand.
void AskUseCarried(uint32_t holeId, void* held) {
    if (UseOf(held)) {   // one use of a ball at a time: the host's word on the first is awaited
        ++g_inFlight;
        return;
    }
    const uint32_t eid = coop::remote_prop::ResolveMirrorEidByActor(held, true);
    if (eid == coop::element::kInvalidId || eid == 0) {   // the resolver answers kInvalidId for "no host prop"
        ++g_carriedNoEid;
        if (!g_carriedNoEidSaid) {
            g_carriedNoEidSaid = true;
            UE_LOGW("bury: the dirtball held for hole %u's use is no host prop this client mirrors -- the use is not asked (counted, said once)",
                    holeId);
        }
        return;
    }
    Pending* const entry = EntryForAsk();
    if (!entry) return SayTableFull();
    const uint32_t id = SendUseCarriedOf(holeId, eid);
    if (id == 0) {
        UE_LOGW("bury: this client's use of hole %u with the held dirtball (prop %u) was not sent: the link took no ask", holeId, eid);
        return;
    }
    UE_LOGI("bury: this client uses the held dirtball (prop %u) on hole %u: asked of the host as request %u", eid, holeId, id);
    *entry = Pending{};
    entry->id = id;
    entry->sentMs = N::NowMs();
    entry->carried = true;
    entry->ball.Set(held);
    if (g_askHook) g_askHook(id, holeId, nullptr);
}

// The asks of the host: the use of a hole copy with the held item, and the fill by a ball.
void AskUse(uint32_t holeId) {
    void* const held = HC::LocalHeld();
    if (!held || !R::IsLive(held)) {   // the game's own verb returns at once on an empty hand
        ++g_emptyHand;
        return;
    }
    if (DU::IsDirtball(held)) return AskUseCarried(holeId, held);   // a clump is no prop_C: it has no record to send
    if (UseOf(held)) {   // one use of an item at a time: the host's word on the first is awaited, and a second would bury it again
        ++g_inFlight;
        if (!g_inFlightSaid) {
            g_inFlightSaid = true;
            UE_LOGW("bury: this client used the item it holds on a hole again before the host answered its first use -- cancelled "
                    "(counted, said once)");
        }
        return;
    }
    Pending* const entry = EntryForAsk();
    if (!entry) return SayTableFull();
    std::optional<HC::Capture> cap = HC::CaptureHeld(held);
    if (!cap) {
        ++g_noCapture;
        if (!g_noCaptureSaid) {
            g_noCaptureSaid = true;
            UE_LOGW("bury: the item held for a hole's use (%ls) has no record the host would take -- the use is not asked (counted, said once)",
                    R::ClassNameOf(held).c_str());
        }
        return;
    }
    // The ask rides the ordered lane ahead of its tail, so the host has the ask when the record completes.
    const uint32_t id = SendUseOf(holeId, cap->record);
    if (id == 0) {
        UE_LOGW("bury: this client's use of hole %u with %ls '%ls' was not sent whole: its item is kept", holeId, cap->pledge.cls.c_str(),
                cap->pledge.name.c_str());
        return;
    }
    UE_LOGI("bury: this client uses %ls '%ls' on hole %u: asked of the host as request %u", cap->pledge.cls.c_str(), cap->pledge.name.c_str(),
            holeId, id);
    *entry = Pending{};
    entry->id = id;
    entry->sentMs = N::NowMs();
    entry->pledge = std::move(cap->pledge);
    if (g_askHook) g_askHook(id, holeId, nullptr);
}

void AskFill(uint32_t holeId, void* ball) {
    if (FillAskOff()) {   // the red arm: the overlap is cancelled and the host is not asked
        ++g_fillOff;
        return;
    }
    const uint32_t eid = coop::remote_prop::ResolveMirrorEidByActor(ball, true);
    if (eid == coop::element::kInvalidId || eid == 0) {   // the resolver answers kInvalidId for "no host prop"
        ++g_noEid;
        if (!g_noEidSaid) {
            g_noEidSaid = true;
            UE_LOGW("bury: a ball overlapped hole %u here and is no host prop this client mirrors -- the fill is not asked (counted, said once)",
                    holeId);
        }
        return;
    }
    for (const Pending& open : g_pending)
        if (open.fill && open.holeId == holeId && open.ball.Is(ball)) return;   // this ball's overlap of this hole is already asked
    Pending* const entry = EntryForAsk();
    if (!entry) return SayTableFull();
    const uint32_t id = SendFillOf(holeId, eid);
    if (id == 0) {
        UE_LOGW("bury: a ball (prop %u) overlapped hole %u here: the link took no ask", eid, holeId);
        return;
    }
    UE_LOGI("bury: a ball (prop %u) overlapped hole %u here: asked of the host as request %u", eid, holeId, id);
    *entry = Pending{};
    entry->id = id;
    entry->fill = true;
    entry->holeId = holeId;
    entry->ball.Set(ball);
    if (g_askHook) g_askHook(id, holeId, ball);
}

// The hole's own verb on a copy of the host's hole: cancelled, and asked of the host. A clump carried by the trash channel (a dirt pile's
// grab, a prop_garbageClump_C of chipType 9) is not asked here: the verb fills a hole only with a held prop_dirtball_C (dirthole.cpp:696),
// so that clump fills through the box overlap (OnOverlapPre) and the Fill ask. The trash lane also takes the use press as a throw while
// a clump is carried (trash_use_intercept.cpp:132-148), so this PRE does not fire for it.
sg::Verdict OnUsedPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    const uint32_t holeId = coop::bury_hole_client::IdOfCopy(call.object);
    if (holeId == 0) return sg::Verdict::Run;   // not a copy of the host's: the game's verb runs as written
    void* const local = coop::players::Registry::Get().Local();
    if (!local || ObjectParam(call, g_playerOff) != local) {
        ++g_notLocal;
        if (!g_notLocalSaid) {
            g_notLocalSaid = true;
            UE_LOGW("bury: a hole copy's use was called here for a player that is not this client's -- cancelled (counted, said once)");
        }
        return sg::Verdict::Cancel;
    }
    AskUse(holeId);
    return sg::Verdict::Cancel;
}

// The hole's box overlap on a copy: cancelled (the host's hole ends it), and a ball is asked of the host.
sg::Verdict OnOverlapPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    void* const other = ObjectParam(call, g_otherOff);
    if (!DU::FillsHole(other)) return sg::Verdict::Run;   // the body does nothing for any other actor
    const uint32_t holeId = coop::bury_hole_client::IdOfCopy(call.object);
    if (holeId == 0) return sg::Verdict::Run;
    if (g_overlapHook) g_overlapHook(holeId, other);
    AskFill(holeId, other);
    return sg::Verdict::Cancel;
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::Verdict (*pre)(const sg::Call&);
};
const Watch kWatches[2] = {{&kRowUsed, kTagUsed, &OnUsedPre}, {&kRowOverlap, kTagOverlap, &OnOverlapPre}};

void RegisterWatches() {
    for (int i = 0; i < 2; ++i) {
        if (g_reg[i] != Reg::Pending) continue;
        if (sg::WatchName(*kWatches[i].row, kWatches[i].tag, kWatches[i].pre, nullptr)) {
            g_reg[i] = Reg::Registered;
            continue;
        }
        g_reg[i] = Reg::Refused;
        UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process a client's use of a hole is not "
                "asked of the host", kWatches[i].row->Name(), kWatches[i].row->Class());
    }
}

void RetireWatches() {
    for (int i = 0; i < 2; ++i) {
        if (g_reg[i] != Reg::Registered) continue;
        sg::UnwatchName(*kWatches[i].row, kWatches[i].tag, kWatches[i].pre, nullptr);
        g_reg[i] = Reg::Pending;
        g_liveSaid = false;
    }
}

// The open request `id`, moved out of the table; false when none is open.
bool Take(uint32_t id, Pending& out) {
    for (Pending& p : g_pending)
        if (p.id == id) {
            out = std::move(p);
            p = Pending{};
            return true;
        }
    return false;
}

// A tail the link refused after its ask went: the host drops the ask at its TTL, so the use is forgotten here, its item kept and the player
// told the host cannot run it (a click inside that TTL is answered busy by the host, which still holds the ask).
void OnTailRefused(uint32_t requestId) {
    Pending p;
    if (!Take(requestId, p)) return;
    ++g_linkRefused;
    UE_LOGW("bury: the link took no more of request %u's item record after its ask went -- the use is dropped and its item is kept", requestId);
    coop::bury_dig_client::SayReason(N::bury_reason::kCannot);
}

// A use the host never answered: it holds an ask for bury_use_wire::kTailTtlMs and sends a Consumed for kConsumedOwedMs, so past both no
// word can come. The entry is freed with its item, which stays in the hand. A bound on the table's resources, not a verdict on the host.
void SweepUses() {
    const uint64_t now = N::NowMs();
    for (Pending& p : g_pending) {
        if (p.id == 0 || p.fill || now - p.sentMs <= coop::bury_use_wire::kUseTtlMs) continue;
        ++g_ttlDropped;
        UE_LOGW("bury: the host gave no word on this client's use, request %u, in %u s -- the entry is freed and its item is kept (counted)", p.id,
                coop::bury_use_wire::kUseTtlMs / 1000);
        p = Pending{};
    }
}

// The host's end of a hole: a fill of it that was granted is answered by nothing but this, so its open request leaves here.
void OnHoleGone(uint32_t holeId) {
    for (Pending& p : g_pending)
        if (p.fill && p.holeId == holeId) p = Pending{};
}

}  // namespace

uint32_t SendUse(uint32_t holeId, const ue_wrap::save_record::SaveRecord& record) {
    Pending* const entry = EntryForAsk();
    if (!entry) {
        SayTableFull();
        return 0;
    }
    const uint32_t id = SendUseOf(holeId, record);
    if (id != 0) {
        *entry = Pending{};
        entry->id = id;
        entry->sentMs = N::NowMs();
    }
    return id;
}

uint32_t SendFill(uint32_t holeId, uint32_t ballEid) {
    Pending* const entry = EntryForAsk();
    if (!entry) {
        SayTableFull();
        return 0;
    }
    const uint32_t id = SendFillOf(holeId, ballEid);
    if (id != 0) {
        *entry = Pending{};
        entry->id = id;
        entry->fill = true;
        entry->holeId = holeId;
    }
    return id;
}

uint32_t SendUseCarried(uint32_t holeId, uint32_t eid) {
    Pending* const entry = EntryForAsk();
    if (!entry) {
        SayTableFull();
        return 0;
    }
    const uint32_t id = SendUseCarriedOf(holeId, eid);
    if (id != 0) {
        *entry = Pending{};
        entry->id = id;
        entry->sentMs = N::NowMs();
        entry->carried = true;
    }
    return id;
}

uint32_t FillsAsked() { return g_fills; }

void SetAnswerHook(AnswerHook hook) { g_answerHook = hook; }

void SetOverlapHook(OverlapHook hook) { g_overlapHook = hook; }

void SetAskHook(AskHook hook) { g_askHook = hook; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_subscribed) {
        g_subscribed = coop::bury_hole_client::SubscribeGone(&OnHoleGone);
        if (!g_subscribed) UE_LOGE("bury: the hole lane's end subscribers are full -- a granted fill's request is never closed by its hole's end");
    }
    if (session && session->role() == N::Role::Client) RegisterWatches();
    else RetireWatches();
}

void Tick() {
    if (!OnClient()) return;
    coop::bury_use_wire::Pump(g_session.load(std::memory_order_acquire), &OnTailRefused);
    SweepUses();
    if (g_liveSaid || g_reg[0] != Reg::Registered || g_reg[1] != Reg::Registered) return;
    // A name watch settles when the game thread resolves its class, and until none is pending there is nothing to read: the slot-table walks
    // of the two readers wait for that, as bury_choke's do.
    if (sg::PendingNameCount() != 0) return;
    g_liveSaid = true;
    if (sg::NameWatchLive(kRowUsed, kTagUsed) && sg::NameWatchLive(kRowOverlap, kTagOverlap))
        UE_LOGI("bury: the client's use gates are live: a hole's own verb and its box overlap");
    else
        UE_LOGE("bury: a client's use gate is dead (resolved into a full table, or dirthole_C declares no such body) -- a use of a hole is not "
                "asked of the host");
}

void OnConsumed(uint32_t requestId) {
    if (g_answerHook) g_answerHook(requestId, true, 0);
    Pending p;
    if (!Take(requestId, p)) {
        if (g_unknown++ == 0)
            UE_LOGW("bury: the host answered request %u as consumed, which this client has no use of -- dropped (counted, said once)", requestId);
        return;
    }
    if (p.fill) {   // a fill carries no item: the host never answers one as consumed
        if (g_unknown++ == 0) UE_LOGW("bury: the host answered request %u as consumed, which was a fill, with no item -- dropped (counted, said once)", requestId);
        return;
    }
    if (p.carried) {   // the ball is the host's own: its end reaches this client as the prop lane's destroy, which lets the hold go
        ++g_consumed;
        return;
    }
    if (!p.pledge.actor.Get()) {   // the item pledged is already gone from this client: nothing is left to destroy
        if (g_pledgeGone++ == 0)
            UE_LOGW("bury: the host answered request %u as consumed, and the item this client pledged to it is already gone (used up or destroyed in "
                    "the round trip) -- nothing to destroy (counted, said once)", requestId);
        return;
    }
    ++g_consumed;
    HC::OnConsumed(p.pledge);   // the item is destroyed if the hand still holds the one pledged; either way it is said there
}

bool OnRefused(const coop::bury_wire::Answer& answer) {
    if (g_answerHook) g_answerHook(answer.requestId, false, answer.reason);
    Pending p;
    if (!Take(answer.requestId, p)) return false;
    ++g_refusedShown;
    UE_LOGI("bury: the host refused this client's use or fill, request %u, reason %u: the item is kept", answer.requestId,
            static_cast<unsigned>(answer.reason));
    // A fill refused as far or dead is about a ball, which another player may have thrown or which is gone, and the hole stands: no hint,
    // since this player did nothing to be told of.
    if (!(p.fill && (answer.reason == N::bury_reason::kFar || answer.reason == N::bury_reason::kDead)))
        coop::bury_dig_client::SayReason(answer.reason);
    return true;
}

void OnDisconnect() {
    if (g_uses != 0 || g_fills != 0 || g_notLocal != 0 || g_ttlDropped != 0 || g_carriedUses != 0 || g_carriedNoEid != 0)
        UE_LOGI("bury: this session this client asked %u use(s) and %u fill(s) of the host (%u refused by the link), %u use(s) with an empty hand, "
                "%u whose item has no record, %u caller(s) that were not its player, %u ball(s) with no host prop, %u fill(s) held back by the red, "
                "%u consumed, %u refused, %u answer(s) of no request of its own, %u use(s) cancelled for an item whose use was in flight, "
                "%u ask(s) not made for want of an open-request entry, %u consumed whose pledged item was already gone, %u use(s) the host never "
                "answered, freed at their time limit; %u use(s) with a held dirtball asked, %u of them not asked for want of a host prop",
                g_uses, g_fills, g_linkRefused, g_emptyHand, g_noCapture,
                g_notLocal, g_noEid, g_fillOff, g_consumed, g_refusedShown, g_unknown, g_inFlight, g_tableFull, g_pledgeGone, g_ttlDropped,
                g_carriedUses, g_carriedNoEid);
    g_uses = g_fills = g_notLocal = g_emptyHand = g_noCapture = g_linkRefused = g_noEid = g_fillOff = 0;
    g_consumed = g_refusedShown = g_unknown = g_inFlight = g_tableFull = g_pledgeGone = g_ttlDropped = 0;
    g_carriedUses = g_carriedNoEid = 0;
    g_notLocalSaid = g_noCaptureSaid = g_noEidSaid = g_inFlightSaid = g_tableFullSaid = g_carriedNoEidSaid = false;
    for (Pending& p : g_pending) p = Pending{};
}

}  // namespace coop::bury_use_client
