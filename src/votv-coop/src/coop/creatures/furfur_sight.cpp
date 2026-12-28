// coop/creatures/furfur_sight.cpp -- see coop/creatures/furfur_sight.h.

#include "coop/creatures/furfur_sight.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/furfur_haunt.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <unordered_set>

UE_FACT_FN(kRowDisappearWendussy, "furfur_sight", L"wendussy_C", L"disappear", Declared);

namespace coop::furfur_sight {
namespace {

namespace N = coop::net;
namespace EL = coop::element;
namespace F = ue_wrap::furfur;
namespace SG = ue_wrap::script_gate;

constexpr int kTag = 0x46460000;         // 'FF'
constexpr float kReachCm = 30000.f;      // the sender's body to the Furfur: it stalks from afar
constexpr float kDreamCm = 5000.f;       // processDream's sphere for a wendigoDreamer about the camera
// A skull's ten fade in bunches: a sender's asks queue up to ten, served at four at once and two a second.
constexpr N::IntentBudget kBudget{4.0f, 2.0f};
constexpr size_t kMaxPending = 10;

// Why a served sighting is refused.
enum class Why : uint8_t { Off, Dead, NoFurfur, NoBody, Reach, NotHaunted, NotShown, QueueFull, Count };
const char* WhyName(Why w) {
    switch (w) {
    case Why::Off: return "furfur_sight_off";
    case Why::Dead: return "the sender is dead";
    case Why::NoFurfur: return "the id names no live Furfur";
    case Why::NoBody: return "the sender has no body here";
    case Why::Reach: return "the sender's body is too far from it";
    case Why::NotHaunted: return "it does not haunt the sender";
    case Why::NotShown: return "it is not shown (away, or already vanishing)";
    case Why::QueueFull: return "the sender's queue is full";
    default: return "?";
    }
}

std::atomic<N::Session*> g_session{nullptr};
DevCounts g_dev;

struct Slot {
    N::IntentQueue<N::FurfurSeenPayload> queue;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;
N::RefusalTally g_tally{"furfur_sight"};

// HOST: each Furfur that ran its `disappear` in this showing (cleared at its next `appear`).
std::unordered_set<void*> g_vanishing;
bool g_holdOwn = false;  // [dev]
bool g_inSeen = false;   // HOST: a client's sighting is running the Furfur's `disappear`

// CLIENT: where this player saw the Furfur on screen, for its next dream.
bool g_dreamPending = false;
ue_wrap::FVector g_dreamAt{};

bool Off() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::furfur_sight_off);
    return off;
}
// [dev] the forged arm's red: the host skips the haunt and shown checks.
bool JudgeOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::furfur_sight_judge_off);
    return off;
}

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
}

void Refuse(uint8_t slot, Why why, void* furfur) {
    if (slot < coop::players::kMaxPeers) ++g_dev.refused[slot];
    g_tally.Note(slot, WhyName(why), N::RefusalTally::Clock::now());
    if (furfur) coop::furfur_haunt::TellState(furfur, slot);  // the asker's copy takes the host's state again
}

// CLIENT: the copy's own sighting. The body stays cancelled; the copy fades here and the host is asked.
SG::Verdict ClientDisappear(void* copy) {
    ++g_dev.met;
    if (Off()) return SG::Verdict::Cancel;
    ue_wrap::FVector at{};
    if (!F::IsFurfur(copy) || !ue_wrap::engine::TryGetActorLocation(copy, at)) return SG::Verdict::Cancel;
    const bool seen = F::WasSeen(copy);
    if (seen) NoteSeen(at.X, at.Y, at.Z);
    const bool faded = F::Fade(copy);
    if (faded) coop::furfur_haunt::NoteFaded(copy);
    const EL::ElementId eid = EL::Registry::Get().EidForActor(copy);
    bool sent = false;
    N::Session* const s = Live(N::Role::Client);
    if (s && eid != EL::kInvalidId) {
        N::FurfurSeenPayload p{};
        p.eid = static_cast<uint32_t>(eid);
        p.onScreen = seen ? 1 : 0;
        sent = s->SendReliable(N::ReliableKind::FurfurSeen, &p, sizeof(p));
        if (sent) ++g_dev.sent;
    }
    UE_LOGI("furfur_sight: this player saw the Furfur eid=%u at %.0f %.0f %.0f (on screen %d): faded %d, host asked %d",
            static_cast<unsigned>(eid), at.X, at.Y, at.Z, seen ? 1 : 0, faded ? 1 : 0, sent ? 1 : 0);
    return SG::Verdict::Cancel;
}

SG::Verdict OnDisappearPre(const SG::Call& call) {
    if (Live(N::Role::Client))
        return coop::furfur_haunt::IsCopy(call.object) ? ClientDisappear(call.object) : SG::Verdict::Run;
    if (!Live(N::Role::Host) || Off()) return SG::Verdict::Run;
    if (g_holdOwn && !g_inSeen) return SG::Verdict::Cancel;
    // HOST: one `disappear` a showing. Its own sight loop may still call one while it fades after a client's.
    if (!g_vanishing.insert(call.object).second) return SG::Verdict::Cancel;
    coop::furfur_haunt::OnHostDisappear(call.object);
    return SG::Verdict::Run;
}

// HOST: one queued sighting, at its serve: the world as it is now.
void Serve(N::Session& s, const N::FurfurSeenPayload& p, uint8_t slot) {
    if (Off()) return Refuse(slot, Why::Off, nullptr);
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) return Refuse(slot, Why::Dead, nullptr);
    const EL::IntentSubject sub =
        EL::IntentTarget::ForClientIntent(s, slot, kReachCm).Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::WorldActor);
    void* const f = sub.actor;
    if (sub.outcome == EL::IntentOutcome::NoBody) return Refuse(slot, Why::NoBody, nullptr);
    if (!f || !F::IsFurfur(f)) return Refuse(slot, Why::NoFurfur, nullptr);
    if (sub.outcome != EL::IntentOutcome::Ok) return Refuse(slot, Why::Reach, f);
    if (!JudgeOff() && coop::furfur_haunt::HauntedSlot(f) != slot) return Refuse(slot, Why::NotHaunted, f);
    if (!JudgeOff() && (F::IsHidden(f) || g_vanishing.count(f))) return Refuse(slot, Why::NotShown, f);
    g_inSeen = true;
    const bool ran = F::Vanish(f);
    g_inSeen = false;
    if (ran) ++g_dev.vanished[slot];
    UE_LOGI("furfur_sight: slot %u saw the Furfur eid=%u -- its disappear ran %d", slot, p.eid, ran ? 1 : 0);
}

std::atomic<bool> g_watched{false};
std::atomic<bool> g_owns{false};

}  // namespace

bool OwnsDisappear() { return g_owns.load(std::memory_order_acquire); }

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched.exchange(true, std::memory_order_acq_rel)) return;
    const bool owns = SG::WatchName(kRowDisappearWendussy, kTag, &OnDisappearPre, nullptr);
    g_owns.store(owns, std::memory_order_release);
    if (!owns)
        UE_LOGE("furfur_sight: the watch on wendussy_C::disappear did not register -- spawn_authority refuses a client's, "
                "and no sighting is asked");
}

void Tick() {
    N::Session* const s = Live(N::Role::Host);
    if (!s) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot)
        g_slots[slot].queue.Serve(kBudget, N::NowMs, [&](const N::FurfurSeenPayload& p) {
            Serve(*s, p, slot);
            return N::Served::Done;
        });
    g_tally.Flush(N::RefusalTally::Clock::now());
}

void OnSeen(const N::FurfurSeenPayload& p, uint8_t senderSlot) {
    if (p.onScreen > 1) return Refuse(senderSlot, Why::NoFurfur, nullptr);
    N::FurfurSeenPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) Refuse(senderSlot, Why::QueueFull, nullptr);
}

void NoteShown(void* furfur) { g_vanishing.erase(furfur); }

void* TakeDream() {
    if (!g_dreamPending || Off() || !Live(N::Role::Client)) return nullptr;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !ue_wrap::engine::TryGetActorLocation(me, at) || Dist2(at, g_dreamAt) > kDreamCm * kDreamCm) {
        UE_LOGI("furfur_sight: this player is past 50 m of where it saw the Furfur -- the game picks the dream");
        return nullptr;
    }
    void* const dream = ue_wrap::reflection::FindClass(L"dream_wend_C");
    g_dreamPending = false;
    UE_LOGI("furfur_sight: this player saw the Furfur -- its nightmare is the Furfur's dream (%d)", dream ? 1 : 0);
    return dream;
}

void NoteSeen(float x, float y, float z) {
    g_dreamPending = true;
    g_dreamAt = ue_wrap::FVector{x, y, z};
}

const DevCounts& DevRead() { return g_dev; }

void DevHoldOwnSight(bool held) { g_holdOwn = held; }

void OnDisconnect() {
    g_vanishing.clear();
    g_dreamPending = false;
    g_holdOwn = false;
    g_tally.Clear();
    g_dev = DevCounts{};
}

}  // namespace coop::furfur_sight
