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
#include "coop/player/level_visit.h"  // kVisitFloorZ
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/event_cue_send.h"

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
#include <string>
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
constexpr float kHearsCm = 500.f;     // playerSwing's own bound on its player
constexpr float kBurst = 2.0f;           // swings served at once before the tool's pace holds
constexpr float kNoReloadPerSecond = 2.0f;  // the pace of a tool whose row gives no reload
constexpr size_t kMaxPending = 8;

N::Session* g_session = nullptr;
bool g_installed = false;
bool g_haveSent = false;
float g_sent = 0.f;  // HOST: the value the clients were last sent
constexpr uint32_t kSaidRep = 1, kSaidHit = 2;  // a read of the game's that fails, said once a session
uint32_t g_said = 0;
struct Asked {};  // one queued swing; the ask carries nothing
coop::roster_ledger::PerSlotState<N::IntentQueue<Asked>> g_queues;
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
    if (!coop::event_cue_send::SendTo(p, slot) || slot >= 0) return;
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
    if (!rep) {
        if (!(g_said & kSaidRep)) UE_LOGW("arir_rep: HOST the reputation does not read -- a change is not told");
        g_said |= kSaidRep;
        return;
    }
    if (std::isfinite(*rep) && !(g_haveSent && *rep == g_sent)) SendValue(*rep, -1);
}

// ---- a client's swing ----

// mainPlayer's `swingMelee` is broadcast as `attack` returns, with the rule of extreme combat on by any swing and else by
// one that hit something, and each following Ariral hears it. What this swing read is kept for the drill (dev::Counts).
void OnAttackPost(const SG::Call& c) {
    if (!Is(N::Role::Client) || !g_session->connected()) return;
    void* const me = PL::Registry::Get().Local();
    static R::BoolOffset s_combat{L"combat"};
    static R::ParamOffset s_hit{L"hit"};
    int32_t byte = 0;
    uint8_t mask = 0;
    ue_wrap::FVector mine{};
    if (!me || c.object != me || !ue_wrap::engine::TryGetActorLocation(me, mine)) return;
    const int32_t hitOff = s_hit.Of(c.function);
    const uint8_t* const hit = hitOff >= 0 ? SG::OutParamPtr(c, hitOff) : nullptr;
    if (!hit && !(g_said & kSaidHit)) {
        g_said |= kSaidHit;
        UE_LOGW("arir_rep: CLIENT the swing's `hit` does not read -- a swing counts by the combat flag alone");
    }
    const bool extreme = s_combat.Of(me, byte, mask) && (static_cast<const uint8_t*>(me)[byte] & mask);
    float nearestSq = -1.f;
    std::vector<EL::Npc*> copies;
    EL::NpcMirrors().Snapshot(copies);
    for (EL::Npc* const copy : copies) {
        void* const actor = copy ? copy->LiveActor() : nullptr;
        ue_wrap::FVector at{};
        if (!actor || !AF::RunsGraph(actor) || !ue_wrap::engine::TryGetActorLocation(actor, at)) continue;
        const float x = at.X - mine.X, y = at.Y - mine.Y, z = at.Z - mine.Z;
        const float sq = x * x + y * y + z * z;
        if (nearestSq < 0.f || sq < nearestSq) nearestSq = sq;
    }
    ++g_counts.seen;
    g_counts.hitRead = hit != nullptr;
    g_counts.hit = hit && *hit;
    g_counts.combat = extreme;
    g_counts.nearestCm = nearestSq < 0.f ? -1.f : std::sqrt(nearestSq);
    if (Red("ask_off") || (!extreme && !g_counts.hit)) return;
    if (nearestSq < 0.f || nearestSq > kHearsCm * kHearsCm) return;
    // One ask a swing: the host finds for itself which of its Arirals hear it.
    if (!g_session->SendReliable(N::ReliableKind::AriralSwingAsk, nullptr, 0)) return;
    ++g_counts.asked;
    UE_LOGI("arir_rep: CLIENT swung beside an Ariral -- the host is told");
}

void Refuse(int slot, const char* why) {
    ++g_counts.refused;
    g_tally.Note(static_cast<uint8_t>(slot), why, N::RefusalTally::Clock::now());
}

// A sender that is alive and stands on this map: its puppet's own height says the last too.
bool OnThisMap(int slot, ue_wrap::FVector& at) {
    PL::Registry& reg = PL::Registry::Get();
    if (reg.LifeOf(static_cast<uint8_t>(slot)) != PL::PuppetLife::Alive || coop::level_visit::SlotBelow(slot)) return false;
    coop::RemotePlayer* const rp = reg.Puppet(static_cast<uint8_t>(slot));
    void* const puppet = rp && rp->HasPose() ? rp->GetActor() : nullptr;
    return puppet && ue_wrap::engine::TryGetActorLocation(puppet, at) && at.Z >= coop::level_visit::kVisitFloorZ;
}

// Every following Ariral the swing reaches from the sender's puppet hears it, as every one in reach of a player's own does.
void Swung(int slot) {
    ue_wrap::weapon_catalog::Swing tool;
    const char* why = nullptr;
    if (!coop::hit_judge::SwingReady(slot, tool, why) && !Red("hand_off")) return Refuse(slot, why);
    ue_wrap::FVector from{};
    if (!OnThisMap(slot, from)) return Refuse(slot, "the sender is not alive on this map");
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(*g_session, static_cast<uint8_t>(slot), kHearsCm);
    std::vector<EL::Npc*> npcs;
    EL::NpcMirrors().Snapshot(npcs);
    int heard = 0;
    why = "no following Ariral in reach";
    for (EL::Npc* const npc : npcs) {
        void* const actor = npc ? npc->LiveActor() : nullptr;
        ue_wrap::FVector at{};
        if (!actor || !AF::RunsGraph(actor) || !ue_wrap::engine::TryGetActorLocation(actor, at)) continue;
        // The game's Ariral answers a player within its 500 cm; no other is asked of the authority.
        const float x = at.X - from.X, y = at.Y - from.Y, z = at.Z - from.Z;
        if (x * x + y * y + z * z > kHearsCm * kHearsCm && !Red("reach_off")) continue;
        const EL::IntentSubject subject = target.Authorize(actor);
        if (!subject && !(subject.outcome == EL::IntentOutcome::OutOfReach && Red("reach_off"))) continue;
        const SP::ActScope swing(actor, static_cast<uint8_t>(slot), SP::kPlayerPawn);  // a slapper keeps whom it hunts
        if (!swing.Serves()) {
            why = "the sender cannot be served";
            continue;
        }
        if (!AF::HearSwing(actor)) {
            why = "the Ariral's own answer did not run";
            continue;
        }
        ++heard;
    }
    if (!heard) return Refuse(slot, why);
    ++g_counts.swings;
    UE_LOGI("arir_rep: HOST slot %d's swing was heard by %d Ariral", slot, heard);
}

// One swing a reload of the tool in the sender's hand, as that player's own game paces it.
N::IntentBudget PaceOf(int slot) {
    ue_wrap::weapon_catalog::Swing tool;
    const bool read = ue_wrap::weapon_catalog::Lookup(coop::hand_item::HeldItem(static_cast<uint8_t>(slot)), tool) && tool.reload > 0.f;
    return {kBurst, read ? 1.0f / tool.reload : kNoReloadPerSecond};
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_installed) return;
    g_installed = true;
    if (!SG::WatchName(kRowAddRep, kTagAddRep, &OnAddPre, &OnAddPost))
        UE_LOGE("arir_rep: no watch on addAriralRep -- each machine keeps its own reputation");
    if (!SG::WatchName(kRowAttack, kTagAttack, nullptr, &OnAttackPost))
        UE_LOGE("arir_rep: no watch on the player's swing -- a client's swing beside an Ariral moves nothing");
}

void Tick() {
    if (!Is(N::Role::Host)) return;
    for (int slot = 1; slot < N::kMaxPeers; ++slot) {
        if (g_queues[slot].empty()) continue;   // the hand is read only for a waiting swing
        g_queues[slot].Serve(PaceOf(slot), N::NowMs, [&](const Asked&) {
            Swung(slot);
            return N::Served::Done;
        });
    }
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

void SendJoin(int slot) {
    if (!Is(N::Role::Host) || (Red("join") && slot == 2)) return;  // the red: the drill's third player is told none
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

void OnSwingAsk(int senderSlot) {
    if (!Is(N::Role::Host) || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    // Before anything is read: a flood must not pay the hand read per message.
    if (g_queues[senderSlot].size() >= kMaxPending) return Refuse(senderSlot, "too many at once");
    if (!g_session->IsSlotWorldReady(senderSlot)) return Refuse(senderSlot, "the sender's world is not ready");
    // The hold the swing was made with is ahead of the ask on the one ordered lane, and may still wait for its own pacing.
    coop::hand_item::ApplyOwedNow(*g_session, static_cast<uint8_t>(senderSlot));
    if (Red("pace_off")) return Swung(senderSlot);
    g_queues[senderSlot].Push(Asked{}, kMaxPending);  // room was checked above
}

void OnDisconnect() {
    if (g_counts.asked || g_counts.swings || g_counts.refused)
        UE_LOGI("arir_rep: session end -- %u swings told, %u run, %u refused", g_counts.asked, g_counts.swings,
                g_counts.refused);
    g_counts = dev::Counts{};
    g_haveSent = false;
    g_said = 0;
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
