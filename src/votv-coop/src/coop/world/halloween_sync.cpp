// coop/world/halloween_sync.cpp -- see coop/world/halloween_sync.h.

#include "coop/world/halloween_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/halloween.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::halloween_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace H  = ue_wrap::halloween;
namespace WA = coop::world_actor_sync;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowGraph, "halloween_sync", L"halloweenMaster_C", L"ExecuteUbergraph_halloweenMaster", Declared);
UE_FACT_FN(kRowCount, "halloween_sync", L"halloweenMaster_C", L"addPumpkin", Declared);
UE_FACT_FN(kRowTake, "halloween_sync", L"halloweenPumpkin_C", L"actionOptionIndex", Declared);
constexpr int kTagMint       = 0x484C574D;  // 'HLWM'
constexpr int kTagCount      = 0x484C5743;  // 'HLWC'
constexpr int kTagTake       = 0x484C5754;  // 'HLWT'
constexpr int32_t kMintEntry = 5264;        // intComs_gamemodeBeginPlay in ExecuteUbergraph_halloweenMaster: the mint
constexpr float kReachCm     = 300.f;       // the game's own use reach, with the pose slack intent_authority adds
constexpr int kHorde         = 13;          // the count that starts the horde
constexpr float kCountMax    = 1000.f;
constexpr N::IntentBudget kBudget{3.0f, 2.0f};   // a hand's pace

N::Session* g_session = nullptr;
bool g_watchTried = false;
bool g_mintDue = false;                     // pumpkins were minted, or stood before the session: Settle looks at them
N::IntentBucket g_bucket[N::kMaxPeers];
N::RefusalTally g_refusals{"halloween_sync"};
R::ParamOffset g_entry{L"EntryPoint"};

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

// [dev] The drill's red arm: nothing of this lane happens, as before it.
bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::halloween_sync_off);
    return off;
}

// The mint has run. The object index lists what it made at the next drain, so the next tick settles it.
void OnMintPost(const sg::Call& c) {
    const int32_t off = c.locals ? g_entry.Of(c.function) : -1;
    int32_t entry = -1;
    if (off >= 0) std::memcpy(&entry, c.locals + off, sizeof(entry));
    if (entry == kMintEntry) g_mintDue = true;
}

// HOST: every pumpkin is enrolled, once its world has settled. CLIENT: its own end; a copy of the host's stays.
void Settle() {
    int n = 0;
    if (Is(N::Role::Host)) {
        if (!WA::IsInstalled() || !coop::host_world_settle::Settled()) return;
        for (void* p : H::Pumpkins()) n += WA::HostEnrollExSpawn(p) ? 1 : 0;
        if (n) UE_LOGI("halloween_sync: the host's %d pumpkin(s) are shared", n);
    } else if (Is(N::Role::Client)) {
        for (void* p : H::Pumpkins())
            if (!WA::IsMirroredActor(p) && ue_wrap::engine::DestroyActor(p)) ++n;
        if (n) UE_LOGI("halloween_sync: this client's own %d pumpkin(s) ended -- the host's are the set", n);
    } else {
        return;
    }
    g_mintDue = false;
}

// CLIENT: a take is the host's to run. A pumpkin with no id is one the host does not have, and nothing is asked.
sg::Verdict OnTakePre(const sg::Call& c) {
    if (!Is(N::Role::Client) || !c.object) return sg::Verdict::Run;
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(c.object);
    N::PumpkinTakeAskPayload p{};
    p.elementId = static_cast<uint32_t>(eid);
    const bool sent = eid != coop::element::kInvalidId && g_session->connected() &&
                      g_session->SendReliable(N::ReliableKind::PumpkinTakeAsk, &p, sizeof(p));
    UE_LOGI("halloween_sync: this player's take of pumpkin eid=%u asked of the host (sent=%d)", p.elementId, sent ? 1 : 0);
    return sg::Verdict::Cancel;
}

// HOST: a pumpkin was counted, whoever took it.
void OnCountPost(const sg::Call& c) {
    if (!Is(N::Role::Host) || !g_session->connected()) return;
    const int count = H::Count(c.object);
    if (count < 0) return;
    N::EventCuePayload p{};
    p.cueId = kCuePumpkins;
    p.x = static_cast<float>(count);
    const bool ok = g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("halloween_sync: %d pumpkin(s) counted -- told to every player (ok=%d)", count, ok ? 1 : 0);
}

}  // namespace

void Install(N::Session* session) {
    if (session != g_session) g_mintDue = true;   // the host's world began before its session
    g_session = session;
    if (Off()) return;
    if (!g_watchTried) {
        g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
        const bool mint = sg::WatchName(kRowGraph, kTagMint, nullptr, &OnMintPost);
        const bool count = sg::WatchName(kRowCount, kTagCount, nullptr, &OnCountPost);
        const bool take = sg::WatchName(kRowTake, kTagTake, &OnTakePre, nullptr);
        if (mint && count && take) UE_LOGI("halloween_sync: the Halloween pumpkins are watched");
        else UE_LOGE("halloween_sync: a watch was refused (the mint %d, the count %d, a take %d)", mint ? 1 : 0, count ? 1 : 0, take ? 1 : 0);
    }
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    if (g_mintDue) Settle();
}

void OnTakeAsk(N::Session& session, const N::PumpkinTakeAskPayload& p, uint8_t slot) {
    if (Off() || !Is(N::Role::Host)) return;
    const auto now = N::RefusalTally::Clock::now();
    if (!g_bucket[slot].Take(kBudget, N::NowMs())) return g_refusals.Note(slot, "past the slot's budget", now);
    if (!session.IsSlotWorldReady(slot)) return g_refusals.Note(slot, "its world is not ready", now);
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead)
        return g_refusals.Note(slot, "the sender is dead", now);
    const coop::element::IntentSubject s = coop::element::IntentTarget::ForClientIntent(session, slot, kReachCm)
        .Resolve(static_cast<coop::element::ElementId>(p.elementId), coop::element::ElementType::WorldActor);
    if (!s) return g_refusals.Note(slot, coop::element::OutcomeName(s.outcome), now);
    if (!H::IsPumpkin(s.actor)) return g_refusals.Note(slot, "not a pumpkin", now);
    // Its own take: the master counts it (OnCountPost) and the pumpkin ends, which the world-actor lane tells.
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    const bool ran = ue_wrap::prop_use::CallActionOptionIndex(s.actor, body, nullptr, {}, 0, nullptr);
    UE_LOGI("halloween_sync: slot %u took pumpkin eid=%u (ran=%d)", static_cast<unsigned>(slot), p.elementId, ran ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCuePumpkins) return false;
    if (Off() || !Is(N::Role::Client) || !(p.x >= 1.f && p.x <= kCountMax) || p.x != std::floor(p.x)) return true;
    const int count = static_cast<int>(p.x);
    void* const master = H::Master();
    const bool horde = count >= kHorde;
    // Its own addPumpkin raises the count by one, says it and laughs.
    const bool wrote = master && H::WriteCount(master, horde ? count : count - 1);
    if (wrote && !horde) ue_wrap::component_calls::CallParamlessNamed(master, L"addPumpkin");
    if (void* const howl = wrote && horde ? R::FindObject(L"wolfhowl") : nullptr)
        ue_wrap::engine::PlaySound2D(master, howl, 1.f, 0.8f, 0.f, true);
    UE_LOGI("halloween_sync: the host counted %d pumpkin(s) (shown here=%d)", count, wrote ? 1 : 0);
    return true;
}

void OnDisconnect() {
    for (N::IntentBucket& b : g_bucket) b.Reset();
    g_refusals.Clear();
    g_mintDue = false;
    g_session = nullptr;
}

}  // namespace coop::halloween_sync
