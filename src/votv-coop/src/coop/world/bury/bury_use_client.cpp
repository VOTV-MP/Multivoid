// coop/world/bury/bury_use_client.cpp -- see coop/world/bury/bury_use_client.h.

#include "coop/world/bury/bury_use_client.h"

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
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

// An open use. Its entry holds the item it pledged and leaves with its own answer, or at bury_use_wire::kUseTtlMs, when the host has given
// up every hold of it.
struct Pending {
    uint32_t id = 0;       // 0: the entry is free
    uint64_t sentMs = 0;   // when it was asked
    HC::Pledge pledge;     // the held item
};

std::atomic<N::Session*> g_session{nullptr};
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[2] = {Reg::Pending, Reg::Pending};
bool g_liveSaid = false;
Pending g_pending[kPendingMax];
R::ParamOffset g_playerOff{L"player"};
R::ParamOffset g_otherOff{L"OtherActor"};
uint32_t g_uses = 0, g_notLocal = 0, g_emptyHand = 0, g_noCapture = 0, g_linkRefused = 0;
uint32_t g_consumed = 0, g_refusedShown = 0, g_unknown = 0, g_inFlight = 0, g_tableFull = 0, g_pledgeGone = 0, g_ttlDropped = 0;
bool g_notLocalSaid = false, g_noCaptureSaid = false, g_inFlightSaid = false, g_tableFullSaid = false;
AnswerHook g_answerHook = nullptr;   // the hostile drill's and the bury drill's
AskHook g_askHook = nullptr;   // the bury drill: the ids of the asks it caused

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

// The entry a new ask is held in: a free one, never one that holds a use: its pledge is the only way the host's Consumed destroys the item
// this client still holds. Null when every entry holds a use.
Pending* EntryForAsk() {
    for (Pending& p : g_pending)
        if (p.id == 0) return &p;
    return nullptr;
}

// The ask's entry refused for want of an entry: counted and said once.
void SayTableFull() {
    ++g_tableFull;
    if (g_tableFullSaid) return;
    g_tableFullSaid = true;
    UE_LOGW("bury: %zu uses of this client are still waiting for the host's word -- a new use is not asked (counted, said once)", kPendingMax);
}

// A use's item pledged to an open request: the actor in the hand, which a second use must not ask for again.
const Pending* UseOf(void* held) {
    for (const Pending& p : g_pending)
        if (p.id != 0 && p.pledge.actor.Is(held)) return &p;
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

// The ask of the host: the use of a hole copy with the held item.
void AskUse(uint32_t holeId) {
    void* const held = HC::LocalHeld();
    if (!held || !R::IsLive(held)) {   // the game's own verb returns at once on an empty hand
        ++g_emptyHand;
        return;
    }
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
    if (g_askHook) g_askHook(id, holeId);
}

// The hole's own verb on a copy of the host's hole: cancelled, and asked of the host. A clump carried by the trash channel (a dirt pile's
// grab, a prop_garbageClump_C of chipType 9) is not asked here: the verb fills a hole only with a held prop_dirtball_C (dirthole.cpp:696),
// and a ball meets the host's hole by the host's own physics. The trash lane also takes the use press as a throw while a clump is carried
// (trash_use_intercept.cpp:132-148), so this PRE does not fire for it.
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

// The hole's box overlap on a copy: cancelled for a ball, since the host's own ball meets the host's hole and its end reaches this client as
// the hole's HoleGone; a copy never fills here.
sg::Verdict OnOverlapPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    void* const other = ObjectParam(call, g_otherOff);
    if (!DU::FillsHole(other)) return sg::Verdict::Run;   // the body does nothing for any other actor
    if (coop::bury_hole_client::IdOfCopy(call.object) == 0) return sg::Verdict::Run;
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
        if (p.id == 0 || now - p.sentMs <= coop::bury_use_wire::kUseTtlMs) continue;
        ++g_ttlDropped;
        UE_LOGW("bury: the host gave no word on this client's use, request %u, in %u s -- the entry is freed and its item is kept (counted)", p.id,
                coop::bury_use_wire::kUseTtlMs / 1000);
        p = Pending{};
    }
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

void SetAnswerHook(AnswerHook hook) { g_answerHook = hook; }

void SetAskHook(AskHook hook) { g_askHook = hook; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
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
    UE_LOGI("bury: the host refused this client's use, request %u, reason %u: the item is kept", answer.requestId,
            static_cast<unsigned>(answer.reason));
    coop::bury_dig_client::SayReason(answer.reason);
    return true;
}

void OnDisconnect() {
    if (g_uses != 0 || g_notLocal != 0 || g_ttlDropped != 0)
        UE_LOGI("bury: this session this client asked %u use(s) of the host (%u refused by the link), %u use(s) with an empty hand, "
                "%u whose item has no record, %u caller(s) that were not its player, "
                "%u consumed, %u refused, %u answer(s) of no request of its own, %u use(s) cancelled for an item whose use was in flight, "
                "%u ask(s) not made for want of an open-request entry, %u consumed whose pledged item was already gone, %u use(s) the host never "
                "answered, freed at their time limit",
                g_uses, g_linkRefused, g_emptyHand, g_noCapture, g_notLocal, g_consumed, g_refusedShown, g_unknown, g_inFlight, g_tableFull,
                g_pledgeGone, g_ttlDropped);
    g_uses = g_notLocal = g_emptyHand = g_noCapture = g_linkRefused = 0;
    g_consumed = g_refusedShown = g_unknown = g_inFlight = g_tableFull = g_pledgeGone = g_ttlDropped = 0;
    g_notLocalSaid = g_noCaptureSaid = g_inFlightSaid = g_tableFullSaid = false;
    for (Pending& p : g_pending) p = Pending{};
}

}  // namespace coop::bury_use_client
