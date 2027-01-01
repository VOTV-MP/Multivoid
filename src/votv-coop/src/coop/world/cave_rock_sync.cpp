// coop/world/cave_rock_sync.cpp -- see coop/world/cave_rock_sync.h.
//
// 0.9.0n antibreatherSPawner_C: `block` runs every 5 s. A valid `brether` sets canPlay and hides `blockRock` with its
// collision off; with none, and GetPlayerPawn(0) past 5000 from it, the rock is shown with its collision on and canPlay
// cleared. Its begin play hides the rock, canPlay unchanged, for a player starting inside.

#include "coop/world/cave_rock_sync.h"

#include "coop/creatures/served_player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/cave_spawner.h"

#include <atomic>

namespace coop::cave_rock_sync {
namespace {

namespace CS = ue_wrap::cave_spawner;
namespace N  = coop::net;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBlock, "cave_rock_sync", L"antibreatherSPawner_C", L"block", Declared);
constexpr int kTag = 0x43415600;  // 'CAV'
constexpr uint8_t kSeams = SP::kPlayerPawn | SP::kPlayerCamera;

// The cave as the host's spawner leaves it.
struct Word {
    bool shut = false;
    bool canPlay = false;
};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_watching = false;
uint32_t g_gen = 0;        // the world the state below belongs to
bool g_served = false;     // HOST: this world's spawner serves the nearest player
bool g_sentValid = false;  // HOST: g_sent is what the guests were last sent
Word g_sent;
bool g_haveWord = false;   // CLIENT: the host's word came in this world
Word g_word;
bool g_held = false;       // [dev] a drill's hold on the send
uint32_t g_fired = 0;      // [dev] the host's block with a guest connected
Counts g_counts;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// A change of world forgets what was served, sent and heard.
void SyncWorld() {
    ue_wrap::world_identity::CurrentWorld();  // a change of world is observed on a read
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (gen == g_gen) return;
    g_gen = gen;
    g_served = g_sentValid = g_haveWord = false;
}

// ---- The host

void Serve(void* spawner) {
    ue_wrap::FVector at{};
    g_served = ue_wrap::engine::TryGetActorLocation(spawner, at) && SP::ServeNearest(spawner, at, kSeams);
}

void Send(N::Session& s, const Word& w, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCueCaveRock;
    p.x = w.shut ? 0.f : 1.f;
    p.y = w.canPlay ? 1.f : 0.f;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("cave_rock_sync: HOST the cave is %s, canPlay=%d, slot %d, sent=%d", w.shut ? "shut" : "open",
            w.canPlay ? 1 : 0, slot, ok ? 1 : 0);
}

// ---- The guest

// The host's word on this guest's own rock. A "shut" waits while this guest's player stands in the mouth of the cave,
// so it is not shut in; the next block asks again.
void ApplyWord(void* spawner) {
    if (g_word.shut && CS::StandsInEntry(spawner, coop::players::Registry::Get().Local())) {
        ++g_counts.waited;
        return;
    }
    if (CS::Write(spawner, g_word.shut, g_word.canPlay))
        ++g_counts.applied;
    else
        UE_LOGW("cave_rock_sync: CLIENT the cave's rock did not take the host's word");
}

// ---- The block, on both

sg::Verdict OnBlockPre(const sg::Call& c) {
    if (!Running(N::Role::Client) || !c.object) return sg::Verdict::Run;
    SyncWorld();
    if (!g_haveWord) return sg::Verdict::Run;
    ApplyWord(c.object);
    ++g_counts.refused;
    return sg::Verdict::Cancel;
}

void OnBlockPost(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || !s->connected() || !c.object) return;
    SyncWorld();
    ++g_fired;
    Word now;
    if (g_held || !CS::Read(c.object, now.shut, now.canPlay)) return;
    if (g_sentValid && now.shut == g_sent.shut && now.canPlay == g_sent.canPlay) return;
    Send(*s, now, -1);
    g_sent = now;
    g_sentValid = true;
}

bool Flag(float v) { return v == 0.f || v == 1.f; }

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    g_watching = sg::WatchName(kRowBlock, kTag, &OnBlockPre, &OnBlockPost);
    if (!g_watching) UE_LOGE("cave_rock_sync: the watch on the cave spawner's block was refused");
}

void Tick() {
    if (!g_watching || !Running(N::Role::Host) || !coop::host_world_settle::Settled()) return;
    SyncWorld();
    if (g_served || !SP::SeamsReady(kSeams)) return;
    if (void* const spawner = CS::Find()) Serve(spawner);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueCaveRock) return false;
    if (!Running(N::Role::Client)) return true;
    if (!Flag(p.x) || !Flag(p.y)) {
        UE_LOGW("cave_rock_sync: a state the host's cave cannot hold -- refused");
        return true;
    }
    SyncWorld();
    g_word.shut = p.x == 0.f;
    g_word.canPlay = p.y == 1.f;
    g_haveWord = true;
    void* const spawner = CS::Find();
    if (spawner) ApplyWord(spawner);
    UE_LOGI("cave_rock_sync: CLIENT the host's cave is %s, canPlay=%d (spawner %d)", g_word.shut ? "shut" : "open",
            g_word.canPlay ? 1 : 0, spawner ? 1 : 0);
    return true;
}

void OnPeerWorldReady(int slot) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || slot <= 0) return;
    SyncWorld();
    void* const spawner = CS::Find();
    if (!spawner) return;
    Serve(spawner);
    Word now;
    if (!g_held && CS::Read(spawner, now.shut, now.canPlay)) Send(*s, now, slot);
}

void OnDisconnect() {
    g_counts = {};
    g_served = g_sentValid = g_haveWord = g_held = false;
}

void DevHold(bool held) { g_held = held; }

uint32_t DevFired() { return g_fired; }

Counts GetCounts() { return g_counts; }

}  // namespace coop::cave_rock_sync
