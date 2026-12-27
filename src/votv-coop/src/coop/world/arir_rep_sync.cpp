// coop/world/arir_rep_sync.cpp -- see coop/world/arir_rep_sync.h.

#include "coop/world/arir_rep_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's red arms
#include "coop/creatures/served_player.h"
#include "coop/element/intent_authority.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_judge.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/sleep_sync.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/weapon_catalog.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace coop::arir_rep_sync {
namespace {

namespace AF = ue_wrap::arir_follower;
namespace EL = coop::element;
namespace N  = coop::net;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace SP = coop::served_player;

UE_FACT_FN(kRowAddRep, "arir_rep_sync", L"lib_C", L"addAriralRep", Declared);
UE_FACT_FN(kRowAttack, "arir_rep_sync", L"mainPlayer_C", L"attack", Declared);
constexpr int kTagAddRep = 0x41525250;  // 'ARRP'
constexpr int kTagAttack = 0x41525253;

constexpr float kRepMost = 100.f;     // addAriralRep's own clamp
constexpr float kWakeRep = 5.f;       // wakeup()'s, at the scale's two ends
constexpr float kHearsCm = 500.f;     // playerSwing's own bound on its player
constexpr N::IntentBudget kBudget{4.0f, 2.0f};  // a client's hits' own pace (coop/player/hit_intent)
constexpr size_t kMaxPending = 8;

N::Session* g_session = nullptr;
bool g_installed = false;
bool g_haveSent = false;
float g_sent = 0.f;  // HOST: the value the clients were last sent
N::SleepPeerState g_rest[N::kMaxPeers] = {};  // HOST: each slot's rest as last told
coop::roster_ledger::PerSlotState<N::IntentQueue<N::AriralSwingAskPayload>> g_queues;
N::RefusalTally g_tally{"arir_rep"};
dev::Counts g_counts;

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

bool Red(const char* arm) {
    static const std::string set = coop::config::ResolveEnum(::coop::config_registry::rows::arir_rep_red);
    return set == arm;
}

float* Field() {
    static R::InstanceOffset s_rep{L"arirReputation"};
    void* const slot = ue_wrap::economy::SaveSlotPtr();
    const int32_t off = slot ? s_rep.Of(slot) : -1;
    return off < 0 ? nullptr : reinterpret_cast<float*>(static_cast<uint8_t*>(slot) + off);
}

bool AddRep(float amount) {
    void* const lib = R::FindClassDefaultObject(L"lib_C");
    void* const context = ue_wrap::world_singleton::Gamemode();
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowAddRep);
    if (!lib || !context || !fn) return false;
    ue_wrap::ParamFrame f(fn.Fn());
    return f.valid() && f.Set<float>(L"rep", amount) && f.Set<void*>(L"__WorldContext", context) && ue_wrap::Call(lib, f);
}

// ---- the value ----

// To one client, or with a slot below 0 to all of them.
void SendValue(float v, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueArirRep;
    p.x = v;
    const bool sent = slot < 0 ? g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                               : g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (!sent || slot >= 0) return;
    g_sent = v;
    g_haveSent = true;
    UE_LOGI("arir_rep: HOST the reputation is %.2f -- every client told", v);
}

SG::Verdict OnAddPre(const SG::Call&) {
    return Is(N::Role::Client) && g_session->connected() && !Red("own") ? SG::Verdict::Cancel : SG::Verdict::Run;
}

void OnAddPost(const SG::Call&) {
    if (!Is(N::Role::Host) || !g_session->connected()) return;
    const float* const rep = Field();
    if (rep && std::isfinite(*rep) && !(g_haveSent && *rep == g_sent)) SendValue(*rep, -1);
}

// ---- a client's wake (HOST) ----

// The gamemode's own scale of the reputation, 0 to 4, as wakeup() asks it; -1 when it cannot be read.
int32_t Tier() {
    static R::InstanceOffset s_handler{L"ariralRepHandler"};
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? s_handler.Of(gm) : -1;
    void* handler = nullptr;
    if (off >= 0) std::memcpy(&handler, static_cast<const uint8_t*>(gm) + off, sizeof(handler));
    if (!handler || !R::IsLive(handler)) return -1;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(handler), L"calcRep"));
    return f.valid() && ue_wrap::Call(handler, f) ? f.Get<int32_t>(L"ReturnValue") : -1;
}

// Every end of a rest but a death's and a leave's went through the client's own wakeup(), a nightmare's begin included.
void OnPeerRest(int slot, N::SleepPeerState state) {
    if (slot < 1 || slot >= N::kMaxPeers) return;
    const N::SleepPeerState was = std::exchange(g_rest[slot], state);
    if (was != N::SleepPeerState::Resting || state == N::SleepPeerState::Resting || !Is(N::Role::Host)) return;
    if (!coop::sleep_sync::PeerAlive(slot) || Red("wake_off")) return;
    const int32_t tier = Tier();
    if (tier < 0) {
        UE_LOGW("arir_rep: HOST slot %d woke, but the reputation's scale did not read", slot);
        return;
    }
    if (tier != 0 && tier != 4) return;
    const float amount = tier == 4 ? kWakeRep : -kWakeRep;
    if (!AddRep(amount)) {
        UE_LOGW("arir_rep: HOST slot %d's wake could not move the reputation", slot);
        return;
    }
    ++g_counts.wakes;
    UE_LOGI("arir_rep: HOST slot %d's wake moved the reputation (%+.0f before the game's scaling)", slot, amount);
}

// ---- a client's swing ----

// mainPlayer's `swingMelee` is broadcast as `attack` returns, when the player can fight, and each Ariral hears it.
void OnAttackPost(const SG::Call& c) {
    if (!Is(N::Role::Client) || !g_session->connected() || Red("ask_off")) return;
    void* const me = PL::Registry::Get().Local();
    static R::BoolOffset s_combat{L"combat"};
    int32_t byte = 0;
    uint8_t mask = 0;
    ue_wrap::FVector mine{};
    if (!me || c.object != me || !ue_wrap::engine::TryGetActorLocation(me, mine)) return;
    if (!s_combat.Of(me, byte, mask) || !(static_cast<const uint8_t*>(me)[byte] & mask)) return;
    std::vector<EL::Npc*> copies;
    EL::NpcMirrors().Snapshot(copies);
    for (EL::Npc* const copy : copies) {
        void* const actor = copy ? copy->LiveActor() : nullptr;
        ue_wrap::FVector at{};
        if (!actor || !AF::RunsGraph(actor) || !ue_wrap::engine::TryGetActorLocation(actor, at)) continue;
        const float x = at.X - mine.X, y = at.Y - mine.Y, z = at.Z - mine.Z;
        if (x * x + y * y + z * z > kHearsCm * kHearsCm) continue;
        const N::AriralSwingAskPayload p{copy->GetId()};
        if (!g_session->SendReliable(N::ReliableKind::AriralSwingAsk, &p, sizeof(p))) continue;
        ++g_counts.asked;
        UE_LOGI("arir_rep: CLIENT swung beside the Ariral %u -- the host is told", p.elementId);
    }
}

void Refuse(int slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(static_cast<uint8_t>(slot), why, N::RefusalTally::Clock::now());
}

void Swung(int slot, const N::AriralSwingAskPayload& p) {
    ue_wrap::weapon_catalog::Swing tool;
    const char* why = nullptr;
    if (!coop::hit_judge::SwingReady(slot, tool, why) && !Red("hand_off")) return Refuse(slot, why);
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(*g_session, static_cast<uint8_t>(slot), kHearsCm);
    const EL::IntentSubject subject = target.Resolve(p.elementId, EL::ElementType::Npc);
    const bool far = subject.outcome == EL::IntentOutcome::OutOfReach;
    if (!subject && !(far && Red("reach_off"))) return Refuse(slot, EL::OutcomeName(subject.outcome));
    if (!AF::RunsGraph(subject.actor)) return Refuse(slot, "the creature named is no following Ariral");
    if (!SP::Serve(subject.actor, static_cast<uint8_t>(slot), SP::kPlayerPawn)) return Refuse(slot, "the sender cannot be served");
    const bool ran = AF::HearSwing(subject.actor);
    SP::Unserve(subject.actor);
    if (!ran) return Refuse(slot, "the Ariral's own answer did not run");
    ++g_counts.swings;
    UE_LOGI("arir_rep: HOST the Ariral %u heard slot %d's swing", p.elementId, slot);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    coop::sleep_sync::SubscribePeerRest(&OnPeerRest);
    if (!SG::WatchName(kRowAddRep, kTagAddRep, &OnAddPre, &OnAddPost))
        UE_LOGE("arir_rep: no watch on addAriralRep -- each machine keeps its own reputation");
    if (!SG::WatchName(kRowAttack, kTagAttack, nullptr, &OnAttackPost))
        UE_LOGE("arir_rep: no watch on the player's swing -- a client's swing beside an Ariral moves nothing");
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        g_queues[slot].Serve(kBudget, N::NowMs, [&](const N::AriralSwingAskPayload& p) {
            Swung(slot, p);
            return N::Served::Done;
        });
    }
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

void SendJoin(int slot) {
    if (!Is(N::Role::Host)) return;
    const float* const rep = Field();
    if (rep && std::isfinite(*rep)) SendValue(*rep, slot);
    else UE_LOGW("arir_rep: HOST the reputation does not read -- slot %d keeps its save's", slot);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueArirRep) return false;
    if (!Is(N::Role::Client) || !std::isfinite(p.x) || std::fabs(p.x) > kRepMost) return true;
    if (float* const rep = Field()) {
        *rep = p.x;
        UE_LOGI("arir_rep: CLIENT the host's reputation %.2f is written in", p.x);
    } else {
        UE_LOGW("arir_rep: CLIENT the host's reputation %.2f found no save slot", p.x);
    }
    return true;
}

void OnSwingAsk(int senderSlot, const N::AriralSwingAskPayload& p) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    if (!g_session->IsSlotWorldReady(senderSlot)) return Refuse(senderSlot, "the sender's world is not ready");
    // The hold the swing was made with is ahead of the ask on the one ordered lane, and may still wait for its own pacing.
    coop::hand_item::ApplyOwedNow(*g_session, static_cast<uint8_t>(senderSlot));
    if (Red("pace_off")) return Swung(senderSlot, p);
    N::AriralSwingAskPayload q = p;
    if (!g_queues[senderSlot].Push(std::move(q), kMaxPending)) Refuse(senderSlot, "too many at once");
}

void OnDisconnect() {
    if (g_counts.wakes || g_counts.asked || g_counts.swings || g_counts.refused)
        UE_LOGI("arir_rep: session end -- %u wakes, %u swings told, %u run, %u refused", g_counts.wakes, g_counts.asked,
                g_counts.swings, g_counts.refused);
    g_counts = dev::Counts{};
    g_haveSent = false;
    for (N::SleepPeerState& rest : g_rest) rest = N::SleepPeerState::Awake;
    g_tally.Clear();
}

namespace dev {

Counts Read() { return g_counts; }

bool ReadValue(float& out) {
    const float* const rep = Field();
    if (rep) out = *rep;
    return rep != nullptr;
}

bool Add(float amount) { return AddRep(amount); }

bool Set(float value) {
    float* const rep = Field();
    if (!rep) return false;
    *rep = value;
    return AddRep(0.f);
}

}  // namespace dev

}  // namespace coop::arir_rep_sync
