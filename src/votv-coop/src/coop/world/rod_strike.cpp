// coop/world/rod_strike.cpp -- see coop/world/rod_strike.h.

#include "coop/world/rod_strike.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's red arms
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/weather_lightning.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"

#include <cmath>
#include <string>
#include <utility>

namespace coop::rod_strike {
namespace {

namespace HI = coop::hand_item;
namespace N  = coop::net;
namespace PL = coop::players;
namespace SG = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowRodUse, "rod_strike", L"prop_lightningRod_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowStrikeBeginPlay, "rod_strike", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagRodUse = 0x524F4431;  // 'ROD1'
constexpr int kTagStrike = 0x524F4432;
constexpr const wchar_t* kRodCls = L"prop_lightningRod_C";

constexpr N::IntentBudget kBudget{4.0f, 2.0f};  // four strikes at once, then two a second
constexpr size_t kMaxPending = 8;

N::Session* g_session = nullptr;
bool g_installed = false;
void* g_rodInUse = nullptr;  // CLIENT: the rod whose use body runs now
coop::roster_ledger::PerSlotState<N::IntentQueue<N::RodStrikeAskPayload>> g_queues;
N::RefusalTally g_tally{"rod_strike"};
dev::Counts g_counts;

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

bool Red(const char* arm) {
    static const std::string set = coop::config::ResolveEnum(::coop::config_registry::rows::rod_strike_red);
    return set == arm;
}

// ---- GUEST ----

// A player on another map strikes that map, which is its own machine's alone.
SG::Verdict OnRodUsePre(const SG::Call& c) {
    const bool ask = Is(N::Role::Client) && !coop::level_visit::Visiting() && !Red("ask_off") && HI::IsLocalHandViewActor(c.object);
    g_rodInUse = ask ? c.object : nullptr;
    return SG::Verdict::Run;
}

void OnRodUsePost(const SG::Call&) { g_rodInUse = nullptr; }

// The rod's strike, borne inside its use body, whose begin play has put it on the ground it hit.
void OnStrikePost(const SG::Call& c) {
    if (!g_rodInUse || !Is(N::Role::Client)) return;
    FVector at{};
    if (!ue_wrap::lightning_strike::ReadLocation(c.object, at)) {
        UE_LOGW("rod_strike: CLIENT the strike's place did not read -- the host is not asked");
        return;
    }
    // The hold goes ahead of the ask on the one ordered lane, for a rod taken up and used within one tick.
    HI::AnnounceHeldNow(*g_session, PL::Registry::Get().Local(), g_rodInUse);
    const N::RodStrikeAskPayload p{{at.X, at.Y, at.Z}};
    if (!g_session->SendReliable(N::ReliableKind::RodStrikeAsk, &p, sizeof(p))) {
        UE_LOGW("rod_strike: CLIENT the ask was not sent");
        return;
    }
    ++g_counts.asked;
    UE_LOGI("rod_strike: CLIENT asked the host for its rod's strike at (%.0f, %.0f, %.0f)", at.X, at.Y, at.Z);
}

// ---- HOST ----

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(slot, why, N::RefusalTally::Clock::now());
}

// A place of this map: finite, in bounds, and above the maps a visit loads below it.
bool OfThisMap(const float (&loc)[3]) {
    for (const float f : loc)
        if (!std::isfinite(f) || std::fabs(f) > N::kMaxCoord) return false;
    return loc[2] >= coop::level_visit::kVisitFloorZ || Red("place_off");
}

void Strike(uint8_t slot, const N::RodStrikeAskPayload& p) {
    if (PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Dead) return Refuse(slot, "the sender is dead");
    const FVector at{p.loc[0], p.loc[1], p.loc[2]};
    if (!coop::weather_lightning::StrikeFor(at, Red("echo") ? -1 : static_cast<int>(slot)))
        return Refuse(slot, "the strike could not be made");
    ++g_counts.made;
    UE_LOGI("rod_strike: HOST slot %u's rod struck at (%.0f, %.0f, %.0f)", static_cast<unsigned>(slot), at.X, at.Y, at.Z);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    const bool use = SG::WatchName(kRowRodUse, kTagRodUse, &OnRodUsePre, &OnRodUsePost);
    const bool strike = SG::WatchName(kRowStrikeBeginPlay, kTagStrike, nullptr, &OnStrikePost);
    if (!use || !strike)
        UE_LOGE("rod_strike: a watch did not register (use=%d strike=%d) -- a guest's rod strikes on its machine alone",
                use ? 1 : 0, strike ? 1 : 0);
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        g_queues[slot].Serve(kBudget, N::NowMs, [&](const N::RodStrikeAskPayload& p) {
            Strike(static_cast<uint8_t>(slot), p);
            return N::Served::Done;
        });
    }
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

void OnAsk(int senderSlot, const N::RodStrikeAskPayload& p) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    if (!OfThisMap(p.loc)) return Refuse(slot, "a place that is not of this map");
    if (!g_session->IsSlotWorldReady(slot)) return Refuse(slot, "the sender's world is not ready");
    // The hand is judged as the ask arrives, not as it is served: the hold it was sent from is ahead of it on the one
    // ordered lane, and may still wait for its own pacing.
    HI::ApplyOwedNow(*g_session, slot);
    if (!HI::HeldClassIsA(slot, kRodCls) && !Red("hand_off")) return Refuse(slot, "the sender holds no lightning rod");
    if (Red("pace_off")) return Strike(slot, p);
    N::RodStrikeAskPayload q = p;
    if (!g_queues[senderSlot].Push(std::move(q), kMaxPending)) Refuse(slot, "too many at once");
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.made || g_counts.refused)
        UE_LOGI("rod_strike: session end -- asked %u, made %u, refused %u", g_counts.asked, g_counts.made, g_counts.refused);
    g_counts = dev::Counts{};
    g_rodInUse = nullptr;
    g_tally.Clear();
}

namespace dev {
Counts Read() { return g_counts; }
}  // namespace dev

}  // namespace coop::rod_strike
