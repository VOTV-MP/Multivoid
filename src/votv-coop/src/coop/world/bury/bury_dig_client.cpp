// coop/world/bury/bury_dig_client.cpp -- see coop/world/bury/bury_dig_client.h.

#include "coop/world/bury/bury_dig_client.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"

#include "l10n/l10n.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/votv_lib.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::bury_dig_client {
namespace {

namespace N  = coop::net;
namespace H  = ue_wrap::dirthole_hole;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// The two dig verbs' own notify bodies (mainPlayer.cpp:12418 for the shovel, prop_rake.cpp:642 for the rake): each carries the notify's
// name as its one parameter, and the dig is the notify named "dig" (the shovel) or "clean" (the rake).
UE_FACT_FN(kRowShovel, "bury", L"mainPlayer_C", L"OnNotifyBegin_810D1C624C726801D77BDDB22791052F", Declared);
UE_FACT_FN(kRowRake, "bury", L"prop_rake_C", L"OnNotifyBegin_0F7346AF4815D1B767E7E1B865F06C02", Declared);
constexpr int kTagShovel = 0x42524453;  // 'BRDS'
constexpr int kTagRake   = 0x42524452;  // 'BRDR'

constexpr uint8_t kHintRefusal = 1;     // the colour the other lanes' refusals use
constexpr size_t kPendingMax = 16;      // the asks whose answer may still come

std::atomic<N::Session*> g_session{nullptr};
bool g_open = false;                    // the local player's dig is open: a hole made now is its
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg[2] = {Reg::Pending, Reg::Pending};
bool g_liveSaid = false;
R::FName g_nameDig{}, g_nameClean{};
bool g_namesMade = false;
constexpr int32_t kOffUnasked = -1, kOffMissing = -2;
int32_t g_off[2] = {kOffUnasked, kOffUnasked};   // the notify's NotifyName parameter in each body's frame
bool g_offSaid = false;
uint32_t g_nextRequest = 1;
uint32_t g_pending[kPendingMax] = {};
size_t g_pendingAt = 0;
uint32_t g_asked = 0, g_refusedLink = 0, g_unread = 0, g_answered = 0, g_unknownAnswers = 0;
AnswerHook g_answerHook = nullptr;   // the hostile drill's

bool OnClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Client;
}

bool Same(const R::FName& a, const R::FName& b) { return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number; }

// Whether the notify the body was called for is the dig's own name.
bool NotifyIs(const sg::Call& call, int which, const R::FName& want) {
    if (g_off[which] == kOffUnasked) {   // asked once per body: a parameter that is not there now is not there on the next notify either
        const int32_t off = R::FindParamOffset(call.function, L"NotifyName");
        g_off[which] = off >= 0 ? off : kOffMissing;
    }
    if (g_off[which] < 0 || !call.locals) {
        if (!g_offSaid) {
            g_offSaid = true;
            UE_LOGE("bury: a dig notify's NotifyName parameter does not resolve -- a client's dig is not told from its other holes");
        }
        return false;
    }
    R::FName n{};
    std::memcpy(&n, call.locals + g_off[which], sizeof(n));
    return Same(n, want);
}

// The dig notify of the local player, shovel or rake: the latch opens. It never cancels: the same notify body also scoops a trash pile
// and digs out a murder kerfuro, and the hole it mints is the choke's to refuse.
sg::Verdict OnDigPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !g_namesMade) return sg::Verdict::Run;
    const bool shovel = call.tag == kTagShovel;
    void* const mine = shovel ? coop::players::Registry::Get().Local() : coop::hand_carry::LocalHeld();
    if (call.object != mine) return sg::Verdict::Run;
    if (!NotifyIs(call, shovel ? 0 : 1, shovel ? g_nameDig : g_nameClean)) return sg::Verdict::Run;
    g_open = true;
    return sg::Verdict::Run;
}

void OnDigPost(const sg::Call&) { g_open = false; }

struct Watch { const ue_wrap::facts::Function* row; int tag; };
const Watch kWatches[2] = {{&kRowShovel, kTagShovel}, {&kRowRake, kTagRake}};

void RegisterWatches() {
    for (int i = 0; i < 2; ++i) {
        if (g_reg[i] != Reg::Pending) continue;
        if (sg::WatchName(*kWatches[i].row, kWatches[i].tag, &OnDigPre, &OnDigPost)) {
            g_reg[i] = Reg::Registered;
            continue;
        }
        g_reg[i] = Reg::Refused;
        UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process a client's dig is not asked "
                "of the host", kWatches[i].row->Name(), kWatches[i].row->Class());
    }
}

void RetireWatches() {
    for (int i = 0; i < 2; ++i) {
        if (g_reg[i] != Reg::Registered) continue;
        sg::UnwatchName(*kWatches[i].row, kWatches[i].tag, &OnDigPre, &OnDigPost);
        g_reg[i] = Reg::Pending;
        g_liveSaid = false;
    }
}

uint32_t NextRequest() {
    const uint32_t id = g_nextRequest++;
    if (g_nextRequest == 0) g_nextRequest = 1;   // 0 is no request
    return id;
}

// The fixed text of each reason the wire names, in the player's language: one text per reason, read the same for a dig, a use and a
// fill. A filter refusal has none: the game's own hint of the verb reached the player through the requester-feedback scope.
const char* ReasonLine(uint8_t reason) {
    switch (reason) {
    case N::bury_reason::kFar:    return l10n::T("That spot is too far from you.");
    case N::bury_reason::kFast:   return l10n::T("You are digging too fast.");
    case N::bury_reason::kCap:    return l10n::T("You have dug too many holes already.");
    case N::bury_reason::kHand:   return l10n::T("The host does not see that item in your hand.");
    case N::bury_reason::kGround: return l10n::T("The ground there cannot be dug.");
    case N::bury_reason::kDead:   return l10n::T("That hole is already gone.");
    case N::bury_reason::kErie:   return l10n::T("That plush cannot be buried.");
    case N::bury_reason::kPlant:  return l10n::T("A plant cannot be buried in a hole.");
    case N::bury_reason::kBusy:   return l10n::T("The host is still busy with your last use.");
    case N::bury_reason::kCannot: return l10n::T("The host cannot run that right now.");
    case N::bury_reason::kNoDirt: return l10n::T("The host does not see dirt on your shovel.");
    default:                      return nullptr;   // kFilter among them
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (session && session->role() == N::Role::Client) {
        if (!g_namesMade) {
            g_nameDig = ue_wrap::fname_utils::StringToFName(L"dig");
            g_nameClean = ue_wrap::fname_utils::StringToFName(L"clean");
            g_namesMade = g_nameDig.ComparisonIndex != 0 && g_nameClean.ComparisonIndex != 0;
        }
        RegisterWatches();
    } else {
        RetireWatches();
    }
}

void Tick() {
    g_open = false;   // one frame: the notify's own body ran inside its call, and no POST follows a faulted one
    if (g_liveSaid || !OnClient() || g_reg[0] != Reg::Registered || g_reg[1] != Reg::Registered) return;
    if (sg::NameWatchLive(kRowShovel, kTagShovel) && sg::NameWatchLive(kRowRake, kTagRake)) {
        g_liveSaid = true;
        UE_LOGI("bury: the client's dig gates are live: the shovel's and the rake's notify");
    } else if (sg::NameWatchSettled(kRowShovel, kTagShovel) && sg::NameWatchSettled(kRowRake, kTagRake)) {
        g_liveSaid = true;
        UE_LOGE("bury: a client's dig gate is dead (resolved into a full table, or its class declares no such body) -- a dig is not asked of the host");
    }
}

void OnDisconnect() {
    if (g_asked != 0 || g_answered != 0 || g_unread != 0)
        UE_LOGI("bury: this session this client asked %u dig(s) of the host (%u refused by the link), %u hole(s) did not read, %u answer(s) shown, "
                "%u answer(s) of no request of its own", g_asked, g_refusedLink, g_unread, g_answered, g_unknownAnswers);
    g_asked = g_refusedLink = g_unread = g_answered = g_unknownAnswers = 0;
    g_open = false;
    g_nextRequest = 1;
    for (uint32_t& id : g_pending) id = 0;
    g_pendingAt = 0;
}

bool OnClientHole(void* hole) {
    if (!g_open) return false;
    H::Hole h;
    if (!H::Read(hole, h)) {
        if (g_unread++ == 0) UE_LOGW("bury: the hole of this client's own dig does not read: it is not asked of the host (counted, said once)");
        return false;
    }
    N::BuryDigAskPayload p{};
    p.op = N::bury_ask_op::kDig;
    p.cls = static_cast<uint8_t>(h.cls);
    p.matType = static_cast<uint8_t>(h.matType >= 0 && h.matType < N::kBuryMatTypeCount ? h.matType : 0);
    p.place[0] = h.at.X;
    p.place[1] = h.at.Y;
    p.place[2] = h.at.Z;
    SendAsk(p);
    return true;
}

uint32_t SendAsk(N::BuryDigAskPayload& p) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    p.requestId = NextRequest();
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::BuryAsk, &p, sizeof(p));
    ++g_asked;
    if (!sent) ++g_refusedLink;
    g_pending[g_pendingAt++ % kPendingMax] = p.requestId;
    UE_LOGI("bury: this client's dig, class %u at %.0f %.0f %.0f, is asked of the host as request %u (sent=%d)", static_cast<unsigned>(p.cls),
            static_cast<double>(p.place[0]), static_cast<double>(p.place[1]), static_cast<double>(p.place[2]), p.requestId, sent ? 1 : 0);
    return sent ? p.requestId : 0;
}

void SetAnswerHook(AnswerHook hook) { g_answerHook = hook; }

uint32_t NextRequestId() { return NextRequest(); }

void SayReason(uint8_t reason) {
    const char* const line = ReasonLine(reason);
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    if (!line || !local || !coop::text::FromUtf8Strict(line, std::strlen(line), &text)) return;
    ue_wrap::votv_lib::AddHint(text, kHintRefusal, local);
}

void OnAnswer(const coop::bury_wire::Answer& answer) {
    if (g_answerHook) g_answerHook(answer.requestId, answer.reason);
    bool known = false;
    for (uint32_t& id : g_pending)
        if (id == answer.requestId) {
            id = 0;
            known = true;
            break;
        }
    if (!known) {
        if (g_unknownAnswers++ == 0)
            UE_LOGW("bury: the host answered request %u, which this client has no record of -- dropped (counted, said once)", answer.requestId);
        return;
    }
    ++g_answered;
    UE_LOGI("bury: the host refused this client's dig, request %u, reason %u", answer.requestId, static_cast<unsigned>(answer.reason));
    SayReason(answer.reason);
}

}  // namespace coop::bury_dig_client
