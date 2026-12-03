// coop/world/ground_hose_client.cpp -- the client's half of the garden hose lane: the host's hoses laid here, and this
// player's hoses told to the host. See coop/world/ground_hose_sync.h.

#include "ground_hose_internal.h"

#include "coop/config/config.h"   // the garden hose drill's red arms
#include "coop/config/config_registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/net_pump.h"
#include "coop/session/poll_timer.h"

#include "ue_wrap/actors/ground_hose.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::ground_hose_sync::detail::client {
namespace {

namespace E = ue_wrap::engine;
namespace H = ue_wrap::ground_hose;
namespace N = coop::net;

constexpr auto kEchoLife = std::chrono::seconds(5);    // a client's route the host has not answered by then was refused
constexpr auto kWaitSaid = std::chrono::seconds(10);   // a state waiting for an end is said once after this long

coop::session::PollTimer g_poll{std::chrono::milliseconds(250)};   // the waiting states only: nothing announces an end's birth

// The host's hoses as last laid here, and this player's own.
struct Known {
    ue_wrap::CachedObjRef ref;
    uint64_t print = 0;
    uint64_t awaiting = 0;   // the print of this player's last route, until the host's state answers it
    Clock::time_point sentAt{};
};
std::unordered_map<std::wstring, Known> g_known;
struct Pending {
    uint8_t op = 0;
    SaveRecord rec;
    Clock::time_point waitSince{};   // the first try that found an end missing; unset until then
    bool waitSaid = false;
};
std::unordered_map<std::wstring, Pending> g_inbox;
bool g_inboxFresh = false;   // a state arrived since the inbox was last tried

// The keys the inbox holds, for a reader that waits on the host's words being laid (the counters).
void CountWaiting() { g_counters.statesWaiting = static_cast<uint32_t>(g_inbox.size()); }

// The one site of a client's intent send. The red arm no_intent (never set) sends none, so the host never lays or takes
// up what this player did.
Sent SendIntent(N::Session& s, const std::vector<uint8_t>& blob) {
    ++g_counters.intentsAttempted;
    static const bool redNoIntent = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_intent";
    if (redNoIntent) return Sent::Withheld;
    const bool ok = coop::blob_chunks::SendBlob(&s, N::ReliableKind::GroundHoseIntent, NextSeq(), blob);
    if (ok) ++g_counters.intentsSent;
    return ok ? Sent::Ok : Sent::Failed;
}

enum class Lay : uint8_t { Done, Waiting, Failed };

// The host's hose on this copy. Waiting: an end of it is not bound here yet, and `waitsFor` names it.
Lay LayHose(const std::wstring& key, const SaveRecord& rec, Clock::time_point now, const char*& waitsFor) {
    void* hose = HoseByKey(key);
    if (hose && H::IsLaying(hose)) return Lay::Done;   // this player is laying it: its route answers
    auto known = g_known.find(key);
    const uint64_t told = Print(rec);
    if (known != g_known.end() && known->second.awaiting) {
        // A state sent before the host had this player's last route would undo it here: the answer is still to come.
        if (told != known->second.awaiting && now - known->second.sentAt < kEchoLife) return Lay::Done;
        known->second.awaiting = 0;
    }
    std::wstring f, sp;
    H::RecordKeys(rec, f, sp);
    void* faucet = ValidKey(f) ? H::FindFaucet(f) : nullptr;
    void* sprinkler = ValidKey(sp) ? coop::prop_key_index::Find(sp) : nullptr;
    if (ValidKey(f) && !faucet) return waitsFor = "faucet", Lay::Waiting;
    if (ValidKey(sp) && !sprinkler) return waitsFor = "sprinkler", Lay::Waiting;
    SaveRecord here;
    const bool have = hose && H::Capture(hose, here);
    if (have && Print(here) == told) {
        // The hose already is what the host says: nothing to apply, which would rebuild its meshes for nothing.
        Known& k = g_known[key];
        k.ref.Set(hose);
        k.print = told;
        Track(hose, key);
        return Lay::Done;
    }
    const bool made = !hose;
    if (made) {
        const auto& p = rec.vectors[0].front();
        hose = H::Spawn({p[0], p[1], p[2]});
        if (!hose) return Lay::Failed;
    }
    {
        Applying applying;
        if (!H::Apply(hose, rec, faucet, sprinkler, ue_wrap::save_record::ClassLoad::Immediate)) {
            if (made) E::DestroyActor(hose);
            return Lay::Failed;
        }
    }
    Known& k = g_known[key];
    k.ref.Set(hose);
    k.print = H::Capture(hose, here) ? Print(here) : told;
    Track(hose, key);
    ++g_counters.statesApplied;
    UE_LOGI("ground_hose: the host's '%ls' laid here (%zu points, faucet %s, sprinkler %s)", key.c_str(),
            rec.vectors[0].size(), faucet ? "tied" : "none", sprinkler ? "tied" : "none");
    return Lay::Done;
}

// This player's hose to the host: its route, when it differs from what the host last said of it.
Verdict SendHose(N::Session& s, void* hose, Clock::time_point now) {
    if (H::IsLaying(hose)) return Verdict::Done;
    SaveRecord rec;
    if (!H::Capture(hose, rec)) return Verdict::Done;
    const std::wstring key = H::KeyOf(hose);
    if (!ValidKey(key) || rec.key != key) return Verdict::Done;
    const std::vector<uint8_t> blob = Blob(kOpState, key, &rec);
    const uint64_t print = Print(rec);
    if (!Sendable(rec, blob, key, print)) return Verdict::Done;
    auto known = g_known.find(key);
    if (known != g_known.end() && known->second.print == print && known->second.ref.Is(hose)) return Verdict::Done;
    switch (SendIntent(s, blob)) {
        case Sent::Failed: return Verdict::Retry;
        case Sent::Withheld: return Verdict::Done;
        case Sent::Ok: break;
    }
    // Known only now that the host has been told: a send that failed leaves nothing a take-up would answer.
    Known& k = g_known[key];
    k.ref.Set(hose);
    k.print = print;
    k.awaiting = print;
    k.sentAt = now;
    Track(hose, key);
    UE_LOGI("ground_hose: this player laid or changed '%ls' (%zu points) -- the host lays it", key.c_str(),
            rec.vectors[0].size());
    return Verdict::Done;
}

}  // namespace

void Tick(N::Session& s, Clock::time_point now) {
    // Before this world is announced a hose's events are the load's: nothing of this player's yet.
    if (!coop::net_pump::HasAnnouncedWorldReady()) {
        g_dirty.clear();
        g_deaths.clear();
        return;
    }
    // A hose this player took up: told the host, unless the death is the lane's own apply of the host's Gone (which forgets
    // the hose first, so the sink never names it).
    if (!g_deaths.empty()) {
        std::vector<Death> deaths;
        deaths.swap(g_deaths);
        for (Death& d : deaths) {
            if (now < d.due) {
                g_deaths.push_back(std::move(d));
                continue;
            }
            auto known = g_known.find(d.key);
            if (known == g_known.end() || known->second.ref.Raw() != d.hose) continue;   // not told, or another hose has the key
            if (SendIntent(s, Blob(kOpGone, d.key, nullptr)) == Sent::Failed) {
                d.due = now + kRetryEvery;
                g_deaths.push_back(std::move(d));
                continue;
            }
            UE_LOGI("ground_hose: this player took up '%ls' -- the host takes it up", d.key.c_str());
            g_known.erase(known);
        }
    }
    if (!g_dirty.empty()) {
        std::vector<Dirty> dirty;
        dirty.swap(g_dirty);
        for (Dirty& d : dirty) {
            void* hose = d.ref.Get();
            if (!hose) continue;
            if (now < d.due || SendHose(s, hose, now) == Verdict::Retry) {
                if (now >= d.due) d.due = now + kRetryEvery;
                g_dirty.push_back(std::move(d));
            }
        }
    }
    // The host's states last: a local edit since is sent first, so an older state cannot undo it. A state is tried when it
    // arrives, and, while its ends are not here, on the poll: nothing announces the birth of an end, and a state waits for
    // it as long as it takes.
    if (g_inbox.empty()) return;
    if (!g_inboxFresh && !g_poll.Due(now)) return;
    g_inboxFresh = false;
    for (auto it = g_inbox.begin(); it != g_inbox.end();) {
        if (it->second.op == kOpGone) {
            if (void* hose = HoseByKey(it->first)) {
                if (!H::IsLaying(hose)) {
                    ForgetTracked(hose);   // its end of play is the host's word, not this player's take-up
                    E::DestroyActor(hose);
                }
            }
            g_known.erase(it->first);
            UE_LOGI("ground_hose: the host's '%ls' went here", it->first.c_str());
            it = g_inbox.erase(it);
            continue;
        }
        // The class loads here when a state needs it: no coil of this player's has to have loaded it.
        if (!H::LoadHoseClass()) {
            ++it;
            continue;
        }
        const char* waitsFor = "";
        const Lay laid = LayHose(it->first, it->second.rec, now, waitsFor);
        if (laid == Lay::Failed) UE_LOGW("ground_hose: the host's '%ls' would not load here -- dropped", it->first.c_str());
        if (laid != Lay::Waiting) {
            it = g_inbox.erase(it);
            continue;
        }
        Pending& pd = it->second;
        if (pd.waitSince == Clock::time_point{}) pd.waitSince = now;
        if (!pd.waitSaid && now - pd.waitSince >= kWaitSaid) {
            pd.waitSaid = true;
            UE_LOGW("ground_hose: the host's '%ls' has waited 10 s for its %s, which is not bound here; it waits on",
                    it->first.c_str(), waitsFor);
        }
        ++it;
    }
    CountWaiting();
}

void OnState(const std::vector<uint8_t>& blob) {
    uint8_t op = 0;
    std::wstring key;
    SaveRecord rec;
    if (!Parse(blob, op, key, rec)) {
        UE_LOGW("ground_hose: a malformed hose state from the host -- dropped");
        return;
    }
    Pending& pd = g_inbox[key];
    pd.op = op;
    pd.rec = std::move(rec);
    pd.waitSince = Clock::time_point{};
    pd.waitSaid = false;
    g_inboxFresh = true;
    ++g_counters.statesReceived;
    CountWaiting();
}

void Reset() {
    g_known.clear();
    g_inbox.clear();
    g_inboxFresh = false;
    CountWaiting();
}

bool DevSend(N::Session& s, const SaveRecord& rec) { return SendIntent(s, Blob(kOpState, rec.key, &rec)) == Sent::Ok; }

void Summary() {
    const Counters& c = g_counters;
    if (c.statesApplied || c.intentsSent)
        UE_LOGI("ground_hose: client session end -- host hoses laid here=%u, intents sent=%u of %u", c.statesApplied,
                c.intentsSent, c.intentsAttempted);
}

}  // namespace coop::ground_hose_sync::detail::client
