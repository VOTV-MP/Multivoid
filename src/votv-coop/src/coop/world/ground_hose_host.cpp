// coop/world/ground_hose_host.cpp -- the host's half of the garden hose lane: what it tells the clients, what it takes of
// them, and what it answers. See coop/world/ground_hose_sync.h.
// Adapted from Watchers of the Void (ElvardFIC/WatchersOfTheVoid, MIT); see THIRD-PARTY-NOTICES.md.

#include "coop/world/ground_hose_sync.h"

#include "ground_hose_internal.h"

#include "coop/config/config.h"   // the garden hose drill's red arms
#include "coop/config/config_registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::ground_hose_sync::detail::host {
namespace {

namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace R = ue_wrap::reflection;
namespace N = coop::net;

constexpr size_t kMaxClientHoses = 64;      // the hoses the host holds that it laid for clients, all told: live, not ever
constexpr size_t kMaxHosesPerSender = 16;   // and one client's share of them
constexpr int kNoSender = -1;               // a maker that left: its hoses stay in the total, in no one's share
constexpr size_t kQueueCap = 32;            // intents waiting for the host's next tick
constexpr size_t kMaxOwedPerSlot = 128;     // answers and joins a slot is owed at once: past it they are dropped, counted
constexpr uint8_t kOweTries = 10;           // a send to a slot is tried this often, each second, before it is dropped
// A client's routes and removals: four at once, then one each two seconds (the dingus report's budget; a hose laid by hand is
// a minute's work). The answers a refused sender is owed have a budget of their own, a hostile flood losing its answers
// (container_break's reply budget). An answer costs the chunks it is sent in, none above the burst (see AnswerCost).
constexpr N::IntentBudget kIntentBudget{4.0f, 0.5f};
constexpr N::IntentBudget kReplyBudget{4.0f, 2.0f};

// What each hose last told the clients.
struct Row {
    ue_wrap::CachedObjRef ref;
    uint64_t print = 0;
};
std::unordered_map<std::wstring, Row> g_rows;
struct Intent {
    int slot = 0;
    uint8_t op = 0;
    std::wstring key;
    SaveRecord rec;
};
std::vector<Intent> g_intents;
// The hoses the host laid for a client, by key, until they go: the live caps are counted from them.
struct Maker {
    int slot = 0;
    void* hose = nullptr;
};
std::unordered_map<std::wstring, Maker> g_makers;
// A word owed to a slot: the host's hose of that key (a state, or an answer), or that it has none (a gone). A refusal's
// answer is charged to the slot's reply budget by its chunks; a joiner's set is not, which a base's whole garden would spend.
struct Owed {
    int slot = 0;
    std::wstring key;
    bool answer = false;
    uint8_t tries = 0;
    Clock::time_point due{};
};
std::vector<Owed> g_owed;
// The keys of the hoses the host held when a slot's save was cut: what that joiner's world holds. At its ready edge each one
// no hose holds now is owed it as a gone, which a list of the live hoses could not say by leaving it out. The shape of
// join_window_baseline's save-time keys (PILE-1C: the keys kept at the cut, reconciled when the slot is world-ready) and of
// building_join's cut of the piece keys.
std::vector<std::wstring> g_cut[N::kMaxPeers];
Clock::time_point g_owedNext{};   // the earliest due time among g_owed, at or before it: ServeOwed does nothing sooner
struct SlotState {
    N::IntentBucket intent, reply;
    bool said[static_cast<size_t>(Refusal::kCount)] = {};
};
coop::roster_ledger::PerSlotState<SlotState> g_slot;   // the sender's budgets and the reasons already said of it

void* Body(int slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

// The one site of the host's state send: to every client, or to one slot. The garden hose drill's red arm no_state (never
// set) sends none, so a client never lays the host's hose.
// A broadcast with no world-ready client has nothing to send, and is no failure to retry: a joiner is owed the host's whole
// set at its ready edge (QueueJoin), so its copy comes from there and not from a send refused to it. A refusal with a ready
// recipient still retries. AnyWorldReadyPeer is the session's own test for zero eligible receivers.
Sent SendState(N::Session& s, const std::vector<uint8_t>& blob, int slot) {
    if (slot < 0 && !s.AnyWorldReadyPeer()) return Sent::Withheld;
    ++g_counters.statesAttempted;
    static const bool redNoState = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_state";
    if (redNoState) return Sent::Withheld;
    const auto kind = N::ReliableKind::GroundHoseState;
    const bool ok = slot < 0 ? coop::blob_chunks::SendBlob(&s, kind, NextSeq(), blob)
                             : coop::blob_chunks::SendBlobToSlot(&s, slot, kind, NextSeq(), blob);
    if (ok) ++g_counters.statesSent;
    return ok ? Sent::Ok : Sent::Failed;
}

// The keys of the hoses standing now that the wire can carry: a hose still being laid has none to send. getData keys a hose
// that had no key yet, and Capture calls it.
void LiveKeys(std::vector<std::wstring>& out) {
    out.clear();
    std::vector<void*> hoses;
    H::ListHoses(hoses);
    for (void* h : hoses) {
        SaveRecord rec;
        if (H::IsLaying(h) || !H::Capture(h, rec)) continue;
        const std::wstring key = H::KeyOf(h);
        if (ValidKey(key)) out.push_back(key);
    }
}

void CountOwed() { g_counters.owedPending = static_cast<uint32_t>(g_owed.size()); }

// A word owed to `slot` about `key`.
void Owe(int slot, const std::wstring& key, bool answer) {
    size_t mine = 0;
    for (Owed& o : g_owed) {
        if (o.slot != slot) continue;
        if (o.key == key) {
            o.answer = o.answer || answer;
            return;
        }
        ++mine;
    }
    if (mine >= kMaxOwedPerSlot) {
        ++g_counters.answersDropped;
        return;
    }
    Owed o;
    o.slot = slot;
    o.key = key;
    o.answer = answer;
    g_owed.push_back(std::move(o));
    g_owedNext = Clock::time_point{};   // a new word is due at once
    CountOwed();
}

// A route or a removal the host did not take: counted by its reason, said once per reason and slot, and answered with the
// host's truth for the key (the host's own finish is the answer to a hose it is laying).
void Refuse(int slot, Refusal why, const std::wstring& key) {
    ++g_counters.refused[static_cast<size_t>(why)];
    SlotState& st = g_slot[slot];
    if (!st.said[static_cast<size_t>(why)]) {
        st.said[static_cast<size_t>(why)] = true;
        UE_LOGW("ground_hose: slot %d's hose '%ls' refused: %s (counted from here, said once per reason)", slot, key.c_str(),
                RefusalName(why));
    }
    if (why != Refusal::LayingOnHost && ValidKey(key)) Owe(slot, key, true);
}

// What is owed for a key, built: Ready (a blob to send), Nothing (settled with no send) or Failed (not readable now).
enum class Truth : uint8_t { Ready, Nothing, Failed };

// The host's truth for `key`: its hose's record, as an answer to a refusal or else a state, or a gone when it holds none.
// Nothing: the hose the host is laying answers itself at its finish, and a record the wire cannot carry is said once by
// Sendable. `hose` and `print` are set when a record is built, for RememberTold.
Truth BuildTruth(const std::wstring& key, bool answer, std::vector<uint8_t>& blob, void*& hose, uint64_t& print) {
    hose = HoseByKey(key);
    if (!hose) {
        blob = Blob(kOpGone, key, nullptr);
        return Truth::Ready;
    }
    if (H::IsLaying(hose)) return Truth::Nothing;
    SaveRecord rec;
    if (!H::Capture(hose, rec) || H::KeyOf(hose) != key || rec.key != key) return Truth::Failed;
    blob = Blob(answer ? kOpAnswer : kOpState, key, &rec);
    print = Print(rec);
    return Sendable(rec, blob, key, print) ? Truth::Ready : Truth::Nothing;
}

// A hose told to one slot is a hose the clients know, so its end is told to all.
void RememberTold(void* hose, const std::wstring& key, uint64_t print) {
    if (g_rows.find(key) != g_rows.end()) return;
    Row row;
    row.ref.Set(hose);
    row.print = print;
    g_rows.emplace(key, std::move(row));
    Track(hose, key);
}

// An answer's price in reply-budget tokens: the chunks it is sent in, at most the burst (a bucket holds no more, and a
// hose of the host's own may be long).
float AnswerCost(const std::vector<uint8_t>& blob) {
    const size_t per = sizeof(N::BlobChunkPayload{}.data);
    const size_t chunks = blob.empty() ? 1 : (blob.size() + per - 1) / per;
    return std::min(static_cast<float>(chunks), kReplyBudget.burst);
}

// One owed word. True when it is settled: sent, withheld by a red arm, or with nothing to send. Only a send that went out is
// counted.
bool Serve(N::Session& s, const Owed& o) {
    if (!s.IsSlotWorldReady(o.slot)) return false;
    std::vector<uint8_t> blob;
    void* hose = nullptr;
    uint64_t print = 0;
    switch (BuildTruth(o.key, o.answer, blob, hose, print)) {
        case Truth::Nothing: return true;
        case Truth::Failed: return false;
        case Truth::Ready: break;
    }
    if (o.answer && !g_slot[o.slot].reply.TakeN(kReplyBudget, N::NowMs(), AnswerCost(blob))) return false;
    const Sent r = SendState(s, blob, o.slot);
    if (r == Sent::Failed) return false;
    if (hose) RememberTold(hose, o.key, print);
    if (r == Sent::Ok) ++(o.answer ? g_counters.answersSent : g_counters.joinsSent);
    return true;
}

void ServeOwed(N::Session& s, Clock::time_point now) {
    if (now < g_owedNext) return;
    std::vector<Owed> owed;
    owed.swap(g_owed);
    for (Owed& o : owed) {
        if (now < o.due) {
            g_owed.push_back(std::move(o));
            continue;
        }
        if (Serve(s, o)) continue;
        if (++o.tries >= kOweTries) {
            ++g_counters.answersDropped;
            continue;
        }
        o.due = now + kRetryEvery;
        g_owed.push_back(std::move(o));
    }
    g_owedNext = Clock::time_point::max();
    for (const Owed& o : g_owed) g_owedNext = std::min(g_owedNext, o.due);
    CountOwed();
}

size_t MadeBy(int slot) {
    size_t n = 0;
    for (const auto& m : g_makers)
        if (m.second.slot == slot) ++n;
    return n;
}

void Route_(N::Session& s, const Intent& in) {
    void* body = Body(in.slot);
    ue_wrap::FVector by{};
    if (!s.IsSlotWorldReady(in.slot)) return Refuse(in.slot, Refusal::NotReady, in.key);
    if (!body || !E::TryGetActorLocation(body, by)) return Refuse(in.slot, Refusal::NoBody, in.key);
    void* hose = HoseByKey(in.key);
    const bool made = !hose;
    if (made && g_makers.size() >= kMaxClientHoses) return Refuse(in.slot, Refusal::LiveCap, in.key);
    if (made && MadeBy(in.slot) >= kMaxHosesPerSender) return Refuse(in.slot, Refusal::SenderCap, in.key);
    Route route;
    Refusal why = Refusal::Malformed;
    if (!JudgeRoute(in.rec, in.key, hose, by, route, why)) return Refuse(in.slot, why, in.key);
    const auto& pts = route.rec.vectors[0];
    if (made) {
        // The host loads the hose class for a client's route: the name is fixed in the wrapper, never a word of the sender's.
        if (!H::LoadHoseClass()) return Refuse(in.slot, Refusal::NoClass, in.key);
        hose = H::Spawn({pts.front()[0], pts.front()[1], pts.front()[2]});
        if (!hose) return Refuse(in.slot, Refusal::SpawnFailed, in.key);
    }
    {
        // The record is the host's own, built by the judge from the checked fields; the class it names is loaded already.
        Applying applying;
        if (!H::Apply(hose, route.rec, route.faucet, route.sprinkler, ue_wrap::save_record::ClassLoad::LookupOnly)) {
            if (made) E::DestroyActor(hose);
            return Refuse(in.slot, Refusal::ApplyFailed, in.key);
        }
    }
    if (made) g_makers[in.key] = Maker{in.slot, hose};
    ++g_counters.routesLaid;
    Track(hose, in.key);
    Note(hose, true);   // the client waits for the host's state of its route
    UE_LOGI("ground_hose: slot %d %s '%ls' (%zu points, sprinkler %s) on the host", in.slot, made ? "laid" : "re-laid",
            in.key.c_str(), pts.size(), route.sprinkler ? "tied" : "none");
}

void Take(N::Session& s, const Intent& in) {
    void* body = Body(in.slot);
    void* hose = HoseByKey(in.key);
    ue_wrap::FVector by{};
    SaveRecord rec;
    if (!s.IsSlotWorldReady(in.slot)) return Refuse(in.slot, Refusal::NotReady, in.key);
    if (!body || !E::TryGetActorLocation(body, by)) return Refuse(in.slot, Refusal::NoBody, in.key);
    if (!hose) return Refuse(in.slot, Refusal::NoHose, in.key);
    if (H::IsLaying(hose)) return Refuse(in.slot, Refusal::LayingOnHost, in.key);
    if (!H::Capture(hose, rec) || rec.vectors.empty()) return Refuse(in.slot, Refusal::CaptureFailed, in.key);
    if (!InTakeReach(by, rec)) return Refuse(in.slot, Refusal::Reach, in.key);
    E::DestroyActor(hose);
    ++g_counters.takesDone;
    UE_LOGI("ground_hose: slot %d took up '%ls'", in.slot, in.key.c_str());
}

// One hose to the clients. Retry: the lane refused the send, try again at its due time.
Verdict SendHose(N::Session& s, void* hose, bool force) {
    if (H::IsLaying(hose)) return Verdict::Done;   // the finish will name it
    SaveRecord rec;
    if (!H::Capture(hose, rec)) return Verdict::Done;   // getData keys a hose that had no key yet
    const std::wstring key = H::KeyOf(hose);
    // groundHose_C's getData always writes the record (a Sequence: each end's key is read only while that end is valid, then
    // the record is built whatever the ends), so a hose with no faucet, no sprinkler or neither still crosses; Capture says
    // None for a missing end. A record keyed to another actor than this hose is not this hose's and is skipped.
    if (!ValidKey(key) || rec.key != key) return Verdict::Done;
    const std::vector<uint8_t> blob = Blob(kOpState, key, &rec);
    const uint64_t print = Print(rec);
    if (!Sendable(rec, blob, key, print)) return Verdict::Done;
    auto row = g_rows.find(key);
    if (!force && row != g_rows.end() && row->second.print == print && row->second.ref.Is(hose)) return Verdict::Done;
    switch (SendState(s, blob, -1)) {
        case Sent::Failed: return Verdict::Retry;
        case Sent::Withheld: return Verdict::Done;
        case Sent::Ok: break;
    }
    if (row == g_rows.end()) {
        UE_LOGI("ground_hose: '%ls' laid (%zu points)", key.c_str(), rec.vectors[0].size());
        row = g_rows.emplace(key, Row{}).first;
    }
    row->second.ref.Set(hose);
    row->second.print = print;
    Track(hose, key);
    return Verdict::Done;
}

}  // namespace

void Tick(N::Session& s, Clock::time_point now) {
    if (!g_intents.empty()) {
        std::vector<Intent> intents;
        intents.swap(g_intents);
        for (const Intent& in : intents) {
            if (in.op == kOpState) Route_(s, in);
            else Take(s, in);
        }
    }
    if (!g_owed.empty()) ServeOwed(s, now);
    // The ends before the records: a key that went and came again is told gone, then laid.
    if (!g_deaths.empty()) {
        std::vector<Death> deaths;
        deaths.swap(g_deaths);
        for (Death& d : deaths) {
            if (now < d.due) {
                g_deaths.push_back(std::move(d));
                continue;
            }
            auto made = g_makers.find(d.key);
            if (made != g_makers.end() && made->second.hose == d.hose) g_makers.erase(made);
            auto row = g_rows.find(d.key);
            if (row == g_rows.end() || row->second.ref.Raw() != d.hose) continue;   // never told, or another hose has the key now
            switch (SendState(s, Blob(kOpGone, d.key, nullptr), -1)) {
                case Sent::Failed:
                    d.due = now + kRetryEvery;
                    g_deaths.push_back(std::move(d));
                    continue;
                case Sent::Withheld:
                case Sent::Ok: break;
            }
            UE_LOGI("ground_hose: '%ls' went", d.key.c_str());
            g_rows.erase(row);
        }
    }
    if (!g_dirty.empty()) {
        std::vector<Dirty> dirty;
        dirty.swap(g_dirty);
        for (Dirty& d : dirty) {
            void* hose = d.ref.Get();
            if (!hose) continue;
            if (now < d.due || SendHose(s, hose, d.force) == Verdict::Retry) {
                if (now >= d.due) d.due = now + kRetryEvery;
                g_dirty.push_back(std::move(d));
            }
        }
    }
}

void OnIntent(N::Session&, int slot, const std::vector<uint8_t>& blob) {
    // The sender's budget is spent before the record is read: a flood costs a key read, an answer under its own budget, and
    // a count.
    Intent in;
    uint8_t op = 0;
    std::wstring key;
    if (!PeekKey(blob, op, key)) key.clear();
    if (!g_slot[slot].intent.Take(kIntentBudget, N::NowMs())) return Refuse(slot, Refusal::Budget, key);
    if (key.empty() || !Parse(blob, in.op, in.key, in.rec, false)) return Refuse(slot, Refusal::Malformed, key);
    if (g_intents.size() >= kQueueCap) return Refuse(slot, Refusal::QueueFull, key);
    in.slot = slot;
    g_intents.push_back(std::move(in));
}

void QueueJoin(int slot) {
    // The joiner's set goes to the joiner alone, as the host's truth for each key: the others have it. The keys are the live
    // hoses', and those its save holds that no hose holds now (BuildTruth makes a gone of a key with no hose), consumed here.
    // The red arm no_join (never set) owes it nothing, so a joiner never has a hose laid, or taken up, since its save was cut.
    static const bool redNoJoin = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_join";
    std::vector<std::wstring> keys;
    LiveKeys(keys);
    std::vector<std::wstring> cut;
    cut.swap(g_cut[slot]);
    for (const std::wstring& key : cut)
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
    for (const std::wstring& key : keys) {
        ++g_counters.joinsAttempted;
        if (!redNoJoin) Owe(slot, key, false);
    }
}

void CaptureCut(int slot) {
    if (slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    LiveKeys(g_cut[slot]);
    UE_LOGI("ground_hose: slot %d's save cut with %zu hose(s) standing", slot, g_cut[slot].size());
}

void ClearCut(int slot) {
    if (slot >= 0 && slot < static_cast<int>(N::kMaxPeers)) g_cut[slot].clear();
}

void OnPeerLeft(int slot) {
    // The leaver's queued intents, the words owed it, and its share of the caps: its hoses stay the host's, and stay counted
    // in the total of live hoses laid for clients, though they are no one's share of it.
    g_intents.erase(std::remove_if(g_intents.begin(), g_intents.end(), [slot](const Intent& in) { return in.slot == slot; }),
                    g_intents.end());
    g_owed.erase(std::remove_if(g_owed.begin(), g_owed.end(), [slot](const Owed& o) { return o.slot == slot; }), g_owed.end());
    CountOwed();
    ClearCut(slot);
    for (auto& m : g_makers)
        if (m.second.slot == slot) m.second.slot = kNoSender;
}

void Reset() {
    g_rows.clear();
    g_intents.clear();
    g_owed.clear();
    g_owedNext = Clock::time_point{};
    CountOwed();
    g_makers.clear();
    for (auto& cut : g_cut) cut.clear();
}

void Summary() {
    const Counters& c = ReadCounters();
    uint32_t refused = 0;
    for (uint32_t n : c.refused) refused += n;
    if (c.statesSent || c.routesLaid || refused)
        UE_LOGI("ground_hose: host session end -- states sent=%u of %u, joins sent=%u of %u, client hoses=%u, takes=%u, "
                "refused=%u, answered=%u, unanswered=%u",
                c.statesSent, c.statesAttempted, c.joinsSent, c.joinsAttempted, c.routesLaid, c.takesDone, refused,
                c.answersSent, c.answersDropped);
}

}  // namespace coop::ground_hose_sync::detail::host

namespace coop::ground_hose_sync {

const char* RefusalName(Refusal why) {
    switch (why) {
        case Refusal::NotReady: return "the sender's world is not ready";
        case Refusal::NoBody: return "the sender has no body with a place";
        case Refusal::Budget: return "past the sender's budget";
        case Refusal::QueueFull: return "the host's queue is full";
        case Refusal::Malformed: return "not a hose record";
        case Refusal::NoHose: return "the host holds no hose of that key";
        case Refusal::LayingOnHost: return "the host's own player is laying it";
        case Refusal::Reach: return "out of the sender's reach";
        case Refusal::NoFaucet: return "no faucet of that key here";
        case Refusal::FaucetTaken: return "the faucet holds another hose";
        case Refusal::FaucetMoved: return "the hose is tied to another faucet";
        case Refusal::NotSprinkler: return "the sprinkler end is no sprinkler";
        case Refusal::SprinklerTaken: return "the sprinkler holds another hose";
        case Refusal::FarSprinkler: return "the last point is not at the sprinkler";
        case Refusal::KeyTaken: return "another actor holds the key";
        case Refusal::BadStart: return "the first point is not at the faucet";
        case Refusal::BadStep: return "two points are too far apart";
        case Refusal::TooLong: return "the route has more points than the host takes";
        case Refusal::LiveCap: return "the host holds the most hoses it lays for clients";
        case Refusal::SenderCap: return "the sender holds the most hoses";
        case Refusal::NoClass: return "the hose class would not load";
        case Refusal::SpawnFailed: return "the host could not make a hose";
        case Refusal::ApplyFailed: return "the hose would not take the record";
        case Refusal::CaptureFailed: return "the host could not read the hose";
        case Refusal::kCount: break;
    }
    return "?";
}

}  // namespace coop::ground_hose_sync
