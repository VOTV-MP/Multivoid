// coop/interactables/deck_play_sync.cpp -- see coop/interactables/deck_play_sync.h.

#include "coop/interactables/deck_play_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/desk_input_sync.h"
#include "coop/interactables/desk_snd_fx.h"
#include "coop/interactables/signal_sync.h"  // RowIdentity, SetRowAppliedListener
#include "coop/net/session.h"

#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_audio.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <optional>

namespace coop::deck_play_sync {
namespace {

namespace CD = ue_wrap::console_desk;
namespace DA = ue_wrap::desk_audio;

UE_FACT_FN(kRowActivate, "deck_play_sync", L"ActorComponent", L"Activate", Declared);
UE_FACT_FN(kRowDeactivate, "deck_play_sync", L"ActorComponent", L"Deactivate", Declared);
UE_FACT_FN(kRowFin, "deck_play_sync", L"analogDScreenTest_C", L"fin", Declared);

using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

bool g_hooksInstalled = false;
bool g_finRefused = false;  // the desk's class loaded without fin(): the lane stays dormant

// Armed only while the session runs AND is wired (the desk_snd_fx shape) --
// SP / menu playback never rings.
std::atomic<bool> g_armed{false};

// The fin() PE bracket depth: >0 while the desk's OnAudioFinished delegate
// callback is executing on this peer (its synchronous stopSound -> Deactivate
// is the NATURAL end -- swallowed, never broadcast).
std::atomic<int> g_finDepth{0};

// GEN GUARD state (GT-only writes: detour + Tick + apply all run on GT).
// g_seenGen  = the highest generation observed (own mints included).
// g_appliedGen = the gen of the playback CURRENTLY live on this peer
//                (0 = none). Set by an organic play mint or a wire play
//                apply; cleared by any stop (wire, organic, or fin).
uint32_t g_seenGen = 0;
uint32_t g_appliedGen = 0;

// Play can precede the next signal list poll by a second.
constexpr auto kRowWait = std::chrono::seconds(5);
struct PendingPlay {
    coop::net::PlayDeckEventPayload play;
    uint8_t senderSlot;
    Clock::time_point deadline;
};
std::optional<PendingPlay> g_pending;

dev::View g_view;              // what the deck row drill reads
bool g_wireActivated = false;  // the replayed playSignal reached its Activate

void OnWorldChange() noexcept { g_pending.reset(); }

// detour -> Tick handoff ring (the desk_snd_fx contract: the Func-patch
// callback runs deep inside dispatch -- no locks, no engine calls, no sends).
struct RingEntry {
    uint8_t op;           // 0=play 1=stop
    int32_t selectIndex;  // play only
};
constexpr int kRingCap = 8;
RingEntry g_ring[kRingCap];
int  g_ringN = 0;
bool g_ringOverflowWarned = false;

// Seam-fire evidence, logged every 60 s when nonzero, so a live run shows whether
// the detours fire at all and at what rate. Always on, at most one line a minute:
// the same shape the desk sound counters use, not the closed-measurement probes'.
std::atomic<uint64_t> g_firesDeactivate{0};
std::atomic<uint64_t> g_sigHits{0};
Clock::time_point g_nextCounterLog{};

// On an empty deck the self-test stop cancels the waiting play.
int g_selfTestStage = 0;  // 0=idle 1=armed-activate 2=armed-deactivate 3=done
Clock::time_point g_selfTestDue{};

// ---- the two seam detours (GT, deep inside engine dispatch) ----

void OnDeckActivate(void* context, void* /*sourceObject*/, void* /*result*/) {
    // (Total Activate fires are already counted by the desk sound counter.)
    if (!g_armed.load(std::memory_order_relaxed) || !DA::IsSignalSound(context)) return;
    if (coop::desk_snd_fx::InWireApply()) {
        g_wireActivated = true;
        return;
    }
    g_pending.reset();
    g_sigHits.fetch_add(1, std::memory_order_relaxed);
    int32_t idx = -1;
    CD::Scalars sc;
    if (CD::ReadScalars(sc)) idx = sc.playSelectIndex;  // post-validation read (mid-playSignal)
    if (g_ringN >= kRingCap) {
        if (!g_ringOverflowWarned) {
            g_ringOverflowWarned = true;
            UE_LOGW("deck_play: ring overflow -- dropping (log-once)");
        }
        return;
    }
    g_ring[g_ringN++] = {0, idx};
}

void OnDeckDeactivate(void* context, void* /*sourceObject*/, void* /*result*/) {
    g_firesDeactivate.fetch_add(1, std::memory_order_relaxed);
    if (coop::desk_snd_fx::InWireApply() || !g_armed.load(std::memory_order_relaxed)) return;
    if (!DA::IsSignalSound(context)) return;
    g_sigHits.fetch_add(1, std::memory_order_relaxed);
    if (g_finDepth.load(std::memory_order_relaxed) > 0) {
        // Natural track end: every peer's own copy fin-stops itself --
        // swallow, but the local playback session IS over (a later organic
        // no-playback stopSound must not broadcast a stale gen).
        g_appliedGen = 0;
        return;
    }
    if (g_appliedGen == 0) return;  // stopSound with nothing playing (power
                                    // toggle / import with idle deck) -- no
                                    // session to terminate, nothing to send
    if (g_ringN >= kRingCap) {
        if (!g_ringOverflowWarned) {
            g_ringOverflowWarned = true;
            UE_LOGW("deck_play: ring overflow -- dropping (log-once)");
        }
        return;
    }
    g_ring[g_ringN++] = {1, -1};
}

// fin() PE bracket (RegisterPre/PostObserver -- the delegate-only dispatch
// census makes fin the single natural-end door; if fin proves EX-dispatched
// these never fire and the gen guard carries correctness alone).
void OnFinPre(void* /*self*/, void* /*function*/, void* /*params*/) {
    g_finDepth.fetch_add(1, std::memory_order_relaxed);
}
void OnFinPost(void* /*self*/, void* /*function*/, void* /*params*/) {
    g_finDepth.fetch_sub(1, std::memory_order_relaxed);
}

// A signal is named by what it holds: the peers' lists differ in order for a moment after every delete, and for good after
// a rename, which puts the row at the end of every list but its author's.
uint64_t RowAt(int32_t index) { return coop::signal_sync::RowIdentity(index); }

// Where the play's signal stands in this peer's list, -1 while it is not there. A row its author could not read is taken by
// the author's index.
int32_t IndexOfRow(const coop::net::PlayDeckEventPayload& p) {
    const int32_t count = ue_wrap::saved_signals::Count();
    if (p.row == 0) return p.selectIndex < count ? p.selectIndex : -1;
    if (RowAt(p.selectIndex) == p.row) return p.selectIndex;
    for (int32_t i = 0; i < count; ++i)
        if (RowAt(i) == p.row) return i;
    return -1;
}

void SendEdge(coop::net::Session* s, uint8_t op, int32_t idx, uint32_t gen) {
    coop::net::PlayDeckEventPayload p{};
    if (op == 0) p.row = RowAt(idx);
    p.op = op;
    p.selectIndex = idx;
    p.gen = gen;
    if (s->role() == coop::net::Role::Host)
        s->SendReliable(coop::net::ReliableKind::PlayDeckEvent, &p, sizeof(p));
    else
        s->SendReliableToSlot(0, coop::net::ReliableKind::PlayDeckEvent, &p, sizeof(p));
}

void ApplyPlay(const coop::net::PlayDeckEventPayload& p, int32_t index, uint8_t senderSlot) {
    CD::Scalars sc;
    if (!CD::EnsureResolved() || !CD::Instance() || !CD::ReadScalars(sc)) {
        UE_LOGW("deck_play: desk unavailable for play gen=%u", p.gen);
        return;
    }
    if (!sc.activePlay) {
        UE_LOGW("deck_play: deck inactive for play gen=%u", p.gen);
        return;
    }
    // Prime the input mirror before playback so the selection never echoes.
    coop::net::DeskInputPayload ip{};
    ip.field = static_cast<uint8_t>(coop::net::DeskInputField::PlaySelectIndex);
    ip.intVal = index;
    coop::desk_input_sync::OnDeskInput(ip, senderSlot);
    {
        coop::desk_snd_fx::ScopedWireApply guard;
        g_wireActivated = false;
        if (!CD::CallDeckPlaySignal()) {
            UE_LOGW("deck_play: playSignal replay failed (gen=%u)", p.gen);
            return;
        }
    }
    g_appliedGen = p.gen;
    if (g_wireActivated) g_view.soundedGen = p.gen;
    static uint64_t s_n = 0;
    UE_LOGI("deck_play: applied play idx=%d gen=%u from slot %u (n=%llu)",
            index, p.gen, senderSlot, (unsigned long long)(++s_n));
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    coop::signal_sync::SetRowAppliedListener(&OnSignalAppended);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    const bool running = s && s->running();
    const bool connected = running && s->connected();
    g_armed.store(connected, std::memory_order_relaxed);
    if (!connected) g_pending.reset();
    if (!running) return;
    if (g_pending && Clock::now() >= g_pending->deadline) {
        UE_LOGI("deck_play: wait expired idx=%d gen=%u", g_pending->play.selectIndex, g_pending->play.gen);
        g_pending.reset();
    }

    // Lazy latched seam install: DA gives the engine-class UFunctions +
    // the signalSound cache; fin resolves once DA holds a live desk.
    if (g_finRefused) return;
    if (!g_hooksInstalled) {
        if (!DA::EnsureResolved()) return;
        const ue_wrap::facts::Resolved finFn = ue_wrap::facts::Resolve(kRowFin);
        if (!finFn) {
            // DA resolved on a live desk, so the desk's class is loaded with its functions: a fin()
            // that does not resolve is a recooked desk, not one still loading. Said once, and the
            // lane stays dormant instead of asking again every tick.
            g_finRefused = true;
            UE_LOGW("deck_play: the desk resolved but fin() did not -- lane dormant (a recook rename?)");
            return;
        }
        const bool a = ue_wrap::ufunction_hook::InstallPostHook(ue_wrap::facts::Resolve(kRowActivate),
                                                                   &OnDeckActivate);
        const bool d = ue_wrap::ufunction_hook::InstallPostHook(ue_wrap::facts::Resolve(kRowDeactivate),
                                                                   &OnDeckDeactivate);
        const bool fp = ue_wrap::game_thread::RegisterPreObserver(finFn, &OnFinPre);
        const bool fq = ue_wrap::game_thread::RegisterPostObserver(finFn, &OnFinPost);
        g_hooksInstalled = true;  // latch (installs are idempotent + process-lifetime)
        UE_LOGI("deck_play: seams installed (Activate=%d Deactivate=%d finPre=%d finPost=%d)",
                a ? 1 : 0, d ? 1 : 0, fp ? 1 : 0, fq ? 1 : 0);
    }

    DA::EnsureResolved();  // keep the comp cache fresh (throttled inside)

    // Flush the detour ring -> wire (the author side of the gen guard).
    if (g_ringN > 0 && s->connected()) {
        for (int i = 0; i < g_ringN; ++i) {
            const RingEntry& e = g_ring[i];
            if (e.op == 0) {
                g_pending.reset();
                const uint32_t gen = ++g_seenGen;
                g_appliedGen = gen;
                SendEdge(s, 0, e.selectIndex, gen);
                g_view.sentGen = gen;
                UE_LOGI("deck_play: organic play idx=%d gen=%u", e.selectIndex, gen);
            } else {
                // g_appliedGen was nonzero at detour time; it may have been
                // cleared by a same-frame fin -- re-check before authoring.
                if (g_appliedGen == 0) continue;
                const uint32_t gen = g_appliedGen;
                g_appliedGen = 0;
                SendEdge(s, 1, -1, gen);
                UE_LOGI("deck_play: organic stop gen=%u", gen);
            }
        }
        g_ringN = 0;
    } else if (g_ringN > 0) {
        g_ringN = 0;  // unwired: local-only playback needs no mirror
    }

    // Dev self-test (host, once per session, 25 s past connect -- outwaits
    // the peer's world load, the desk_snd measured bound).
    static const bool s_selftest = coop::config::ResolveFlag(::coop::config_registry::rows::deck_selftest);
    if (s_selftest && s->role() == coop::net::Role::Host && s->connected()) {
        const auto now = Clock::now();
        if (g_selfTestStage == 0) {
            g_selfTestStage = 1;
            g_selfTestDue = now + std::chrono::seconds(25);
        } else if (g_selfTestStage == 1 && now >= g_selfTestDue) {
            if (!DA::EnsureResolved()) {
                g_selfTestDue = now + std::chrono::seconds(5);  // desk not up yet -- re-arm
            } else {
                const bool ok = DA::SelfTestSignalSound(true);
                UE_LOGI("deck_play: SELFTEST activate %s (expect organic play)",
                        ok ? "fired" : "FAILED");
                g_selfTestStage = 2;
                g_selfTestDue = now + std::chrono::seconds(2);
            }
        } else if (g_selfTestStage == 2 && now >= g_selfTestDue) {
            const bool ok = DA::SelfTestSignalSound(false);
            UE_LOGI("deck_play: SELFTEST deactivate %s (expect organic stop)",
                    ok ? "fired" : "FAILED");
            g_selfTestStage = 3;
        }
    }

    // Seam-fire evidence, on a 60 s cadence when nonzero.
    const auto now = Clock::now();
    if (g_nextCounterLog == Clock::time_point{}) g_nextCounterLog = now + std::chrono::seconds(60);
    if (now >= g_nextCounterLog) {
        g_nextCounterLog = now + std::chrono::seconds(60);
        const uint64_t de = g_firesDeactivate.exchange(0, std::memory_order_relaxed);
        const uint64_t sh = g_sigHits.exchange(0, std::memory_order_relaxed);
        if (de || sh)
            UE_LOGI("deck_play: seam counters /60s: Deactivate=%llu sigHits=%llu",
                    (unsigned long long)de, (unsigned long long)sh);
    }
}

void OnSignalAppended() {
    if (!g_pending) return;
    const int32_t index = IndexOfRow(g_pending->play);
    if (index < 0) return;
    const PendingPlay pending = *g_pending;
    g_pending.reset();
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->connected() && Clock::now() < pending.deadline)
        ApplyPlay(pending.play, index, pending.senderSlot);
}

void OnPlayDeck(const coop::net::PlayDeckEventPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || senderSlot >= coop::net::kMaxPeers || !p.gen) return;
    if (p.op > 1 || (p.op == 0 && p.selectIndex < 0)) {
        UE_LOGW("deck_play: invalid op=%u idx=%d from slot %u", p.op, p.selectIndex, senderSlot);
        return;
    }
    if (g_seenGen < p.gen) g_seenGen = p.gen;

    if (p.op == 0) {
        if (g_pending && p.gen <= g_pending->play.gen) return;
        g_pending.reset();
        const int32_t index = IndexOfRow(p);
        if (index < 0) {
            g_view.earlyGen = p.gen;
            static const bool s_waitOff = coop::config::ResolveFlag(::coop::config_registry::rows::deck_row_wait_off);
            if (s_waitOff) return;
            g_pending = PendingPlay{p, senderSlot, Clock::now() + kRowWait};
            UE_LOGI("deck_play: waiting for row %016llx idx=%d gen=%u", static_cast<unsigned long long>(p.row), p.selectIndex, p.gen);
            return;
        }
        ApplyPlay(p, index, senderSlot);
        return;
    }

    if (g_pending && p.gen >= g_pending->play.gen) {
        UE_LOGI("deck_play: stop gen=%u cancelled pending play gen=%u", p.gen, g_pending->play.gen);
        g_pending.reset();
        if (g_appliedGen == 0) return;
    }
    // stop: the gen guard -- the CURRENT playback's stop applies, and a newer one's that never started here (its row did not
    // come): on its author's deck that playback replaced the one still sounding here.
    if (g_appliedGen == 0 || p.gen < g_appliedGen) {
        UE_LOGI("deck_play: stale stop gen=%u dropped (applied=%u, from slot %u)",
                p.gen, g_appliedGen, senderSlot);
        return;
    }
    if (!CD::EnsureResolved() || !CD::Instance()) return;
    {
        coop::desk_snd_fx::ScopedWireApply guard;
        CD::CallDeckStopSound();
    }
    g_appliedGen = 0;
    UE_LOGI("deck_play: applied stop gen=%u from slot %u", p.gen, senderSlot);
}

void OnPeerLeft(int slot) {
    if (g_pending && g_pending->senderSlot == slot) g_pending.reset();
}

dev::View dev::Read() { return g_view; }

void OnDisconnect() {
    g_pending.reset();
    g_view = {};
    g_seenGen = 0;
    g_appliedGen = 0;
    g_ringN = 0;
    g_ringOverflowWarned = false;
    g_finDepth.store(0, std::memory_order_relaxed);  // paranoia: pre/post pair synchronously
    g_selfTestStage = 0;
    g_selfTestDue = {};
    g_armed.store(false, std::memory_order_relaxed);
    // Seam hooks are process-lifetime (transparent forwarders); the armed
    // gate silences them outside a session.
}

}  // namespace coop::deck_play_sync
