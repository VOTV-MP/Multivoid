// coop/world/ground_hose_sync.cpp -- the lane's core: what it takes from the game, and the receivers. The host's half is
// ground_hose_host.cpp, the client's ground_hose_client.cpp. See coop/world/ground_hose_sync.h.
// Adapted from Watchers of the Void (ElvardFIC/WatchersOfTheVoid, MIT); see THIRD-PARTY-NOTICES.md.

#include "coop/world/ground_hose_sync.h"

#include "ground_hose_internal.h"

#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/actor_end_play.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::ground_hose_sync {

namespace detail {
int g_applying = 0;
Counters g_counters;
std::vector<Dirty> g_dirty;
std::vector<Death> g_deaths;
}  // namespace detail

namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using detail::Clock;

// What changes a hose a player can reach is announced by the game, so the lane watches it and polls none of it (the client's
// waiting states are the one poll, in ground_hose_client.cpp). Watched:
// finish (the route is final; prop_sprinkler's connectHose writes the sprinkler AFTER its finish, so the record is read at
// the next drain, and processKeys, the load's tie of a saved hose to its faucet, also finishes it and is no player's),
// detachSprinkler (the sprinkler cut) and gen from another actor's script (the faucet's pickup, which drops the first
// point and clears `faucet`). Not watched: resume (the tick on; its finish comes, and IsLaying reads the tick where a
// decision needs it), addPoint and ReceiveTick (the laying, point by point: not final). A hose's end is the engine's end of
// play, the moment of the destroy, where the object index's delete list reports at the purge, tens of seconds later.
UE_FACT_FN(kRowFinish, "ground_hose_sync", L"groundHose_C", L"finish", Declared);
UE_FACT_FN(kRowDetach, "ground_hose_sync", L"groundHose_C", L"detachSprinkler", Declared);
UE_FACT_FN(kRowGen, "ground_hose_sync", L"groundHose_C", L"gen", Declared);
constexpr int kTagFinish = 0x47485346;   // 'GHSF'
constexpr int kTagDetach = 0x47485344;   // 'GHSD'
constexpr int kTagGen = 0x47485347;      // 'GHSG'

constexpr auto kSweepEvery = std::chrono::seconds(1);
constexpr auto kAssemblyTtl = std::chrono::seconds(20);

std::atomic<coop::net::Session*> g_session{nullptr};
coop::blob_chunks::Assembler g_asmState, g_asmIntent;
Clock::time_point g_lastSweep{};
uint32_t g_blobSeq = 0;
bool g_installed = false;
bool g_watchTaken = false, g_watchSettled = false;
std::unordered_map<void*, std::wstring> g_tracked;   // the hoses a peer has told, by pointer, for the sink: key

bool Active() {
    coop::net::Session* s = detail::Live();
    return s && (s->role() == coop::net::Role::Host || s->role() == coop::net::Role::Client);
}

// processKeys is the load's tie of a saved hose to its faucet, and it finishes the hose: no player did that.
bool IsLoad(const sg::Call& c) {
    return c.callerFunction && R::NameEquals(R::NameOf(c.callerFunction), L"processKeys");
}

void OnFinishPost(const sg::Call& c) {
    if (detail::g_applying > 0 || IsLoad(c)) return;
    detail::Note(c.object, false);
}

void OnDetachPost(const sg::Call& c) {
    if (detail::g_applying > 0) return;
    detail::Note(c.object, false);
}

// gen from the hose's own finish and its construction is covered; from another actor's script it is the faucet's pickup.
void OnGenPost(const sg::Call& c) {
    if (detail::g_applying > 0 || !c.callerObject || c.callerObject == c.object) return;
    detail::Note(c.object, false);
}

// The engine's end of play of any actor. A destroy is a hose taken up or cut away; a level's end is not.
void OnEndPlay(void* actor, ue_wrap::actor_end_play::Reason reason) {
    if (reason != ue_wrap::actor_end_play::Reason::Destroyed || g_tracked.empty()) return;
    auto it = g_tracked.find(actor);
    if (it == g_tracked.end()) return;
    detail::Death d;
    d.hose = actor;
    d.key = std::move(it->second);
    detail::g_deaths.push_back(std::move(d));
    g_tracked.erase(it);
}

void SettleWatch() {
    if (!g_installed || g_watchSettled) return;
    sg::ResolvePendingNames();
    const bool taken = g_watchTaken;
    if (taken && !(sg::NameWatchSettled(kRowFinish, kTagFinish) && sg::NameWatchSettled(kRowDetach, kTagDetach) &&
                   sg::NameWatchSettled(kRowGen, kTagGen)))
        return;
    g_watchSettled = true;
    if (taken && sg::NameWatchLive(kRowFinish, kTagFinish) && sg::NameWatchLive(kRowDetach, kTagDetach) &&
        sg::NameWatchLive(kRowGen, kTagGen))
        UE_LOGI("ground_hose: the watches on the hose's finish, detachSprinkler and gen are live");
    else
        UE_LOGE("ground_hose: a watch on the hose is dead or refused -- a hose a player lays or cuts reaches no one");
}

void Reset() {
    detail::host::Reset();
    detail::client::Reset();
    detail::ForgetUnsendable();
    detail::g_dirty.clear();
    detail::g_deaths.clear();
    g_tracked.clear();
}

void OnWorldChange() noexcept { Reset(); }

}  // namespace

namespace detail {

coop::net::Session* Live() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() ? s : nullptr;
}

uint32_t NextSeq() { return ++g_blobSeq; }

// A hose a player changed, to be read at the next drain.
void Note(void* hose, bool force) {
    if (!hose || !Active()) return;
    for (Dirty& d : g_dirty) {
        if (d.ref.Raw() == hose) {
            d.force = d.force || force;
            return;
        }
    }
    Dirty d;
    d.ref.Set(hose);
    d.force = force;
    g_dirty.push_back(std::move(d));
}

void Track(void* hose, const std::wstring& key) { g_tracked[hose] = key; }
void ForgetTracked(void* hose) { g_tracked.erase(hose); }

}  // namespace detail

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_installed) return;
    g_installed = true;
    g_watchTaken = sg::WatchName(kRowFinish, kTagFinish, nullptr, &OnFinishPost);
    g_watchTaken = sg::WatchName(kRowDetach, kTagDetach, nullptr, &OnDetachPost) && g_watchTaken;
    g_watchTaken = sg::WatchName(kRowGen, kTagGen, nullptr, &OnGenPost) && g_watchTaken;
    if (!g_watchTaken) UE_LOGE("ground_hose: the script gate refused a watch on the hose -- a hose a player lays reaches no one");
    if (!ue_wrap::actor_end_play::AddSink(&OnEndPlay))
        UE_LOGE("ground_hose: the end-of-play sink table is full -- a hose taken up reaches no one");
    if (!ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange, "ground_hose_sync"))
        UE_LOGE("ground_hose: the world-change list is full -- a hose of the last world is held in the next");
}

void Tick() {
    SettleWatch();
    coop::net::Session* s = detail::Live();
    if (!s) return;
    const Clock::time_point now = Clock::now();
    if (now - g_lastSweep >= kSweepEvery) {
        g_lastSweep = now;
        if (!g_asmState.Idle()) g_asmState.Sweep(now, kAssemblyTtl);
        if (!g_asmIntent.Idle()) g_asmIntent.Sweep(now, kAssemblyTtl);
    }
    if (s->role() == coop::net::Role::Host) detail::host::Tick(*s, now);
    else if (s->role() == coop::net::Role::Client) detail::client::Tick(*s, now);
}

void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    coop::net::Session* s = detail::Live();
    if (!s || s->role() != coop::net::Role::Client || senderSlot != 0) return;
    std::vector<uint8_t> blob;
    if (!g_asmState.OnChunk(p, 0, blob)) return;
    detail::client::OnState(blob);
}

void OnIntentChunk(const coop::net::BlobChunkPayload& p, int senderSlot) {
    coop::net::Session* s = detail::Live();
    if (!s || s->role() != coop::net::Role::Host || senderSlot <= 0 || senderSlot >= static_cast<int>(coop::net::kMaxPeers))
        return;
    std::vector<uint8_t> blob;
    if (!g_asmIntent.OnChunk(p, static_cast<uint8_t>(senderSlot), blob)) return;
    detail::host::OnIntent(*s, senderSlot, blob);
}

void QueueConnectBroadcastForSlot(int slot) {
    coop::net::Session* s = detail::Live();
    if (!s || s->role() != coop::net::Role::Host) return;
    detail::host::QueueJoin(slot);
}

void CaptureJoinKeys(int slot) { detail::host::CaptureCut(slot); }

void ClearJoinKeys(int slot) { detail::host::ClearCut(slot); }

void OnPeerLeftSlot(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    g_asmIntent.ClearSlot(static_cast<uint8_t>(slot));
    detail::host::OnPeerLeft(slot);
}

const Counters& ReadCounters() { return detail::g_counters; }

bool DevSendIntent(const ue_wrap::save_record::SaveRecord& rec) {
    coop::net::Session* s = detail::Live();
    return s && s->role() == coop::net::Role::Client && detail::client::DevSend(*s, rec);
}

void OnDisconnect() {
    detail::host::Summary();
    detail::client::Summary();
    detail::g_counters = Counters{};
    Reset();
    g_asmState.Clear();
    g_asmIntent.Clear();
    g_session.store(nullptr);
}

}  // namespace coop::ground_hose_sync
