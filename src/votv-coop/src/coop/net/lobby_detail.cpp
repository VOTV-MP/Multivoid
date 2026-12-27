// coop/net/lobby_detail.cpp -- see coop/net/lobby_detail.h.

#include "coop/net/lobby_detail.h"

#include "coop/net/http_client.h"
#include "coop/net/lobby_client.h"
#include "json_util.h"              // internal, co-located in src/coop/net/
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>
#include <utility>

namespace coop::net::lobby_detail {
namespace {

namespace J = coop::net::jsonu;

constexpr size_t kBodyCap = 64 * 1024;    // a detail is about 2 KB; a cap well above it, far under a list's
constexpr int kTimeoutMs = 8000;
constexpr int64_t kFreshMs = 30 * 1000;   // a held answer this young is not asked for again
constexpr size_t kNickBytes = 80;         // its cap on a nick
constexpr size_t kDescBytes = 240;        // and on a description
constexpr int kMaxSeconds = 2678400;      // 31 days

struct Entry {
    std::string master;
    std::string id;
    Detail d;
    int64_t atMs = 0;        // when the held answer landed; 0 before the first
    bool inFlight = false;
    uint32_t answers = 0;    // answers that landed for the pair, whatever they said
};

std::mutex g_mu;
std::vector<Entry> g_entries;   // at most kMaxEntries; guarded by g_mu
uint64_t g_epoch = 0;           // bumped by ClearDetails: an answer for an older epoch lands nowhere
std::atomic<uint64_t> g_generation{0};   // bumped under g_mu where an answer lands and where the cache is cleared
constexpr size_t kMaxEntries = 64;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Entry* FindLocked(const std::string& master, const std::string& id) {
    for (Entry& e : g_entries)
        if (e.id == id && e.master == master) return &e;
    return nullptr;
}

const char* StateName(State s) {
    switch (s) {
        case State::None: return "none";
        case State::Loading: return "loading";
        case State::Ready: return "ready";
        case State::Gone: return "gone";
        case State::OldMaster: return "old master";
        case State::TooMany: return "too many asks";
        case State::Failed: return "failed";
    }
    return "?";
}

// The master's answer as a state, and, for a detail, its fields in `d`. 404 `unknown_lobby` is the lobby being gone;
// exactly `{"error":"not found"}` is a master that has no such route; any other 404 (a proxy's) is no answer.
State Interpret(const http::Response& resp, Detail& d) {
    if (!resp.ok) return State::Failed;
    if (resp.status == 429) return State::TooMany;
    J::Json j;
    if (resp.status == 404) {
        if (J::IsOldMasterNotFound(resp)) return State::OldMaster;
        return (J::ParseObject(resp.body, j) && J::Str(j, "error") == "unknown_lobby") ? State::Gone : State::Failed;
    }
    if (resp.status != 200 || !J::ParseObject(resp.body, j)) return State::Failed;
    const auto players = j.find("players");
    const auto desc = j.find("desc");
    if (players == j.cend() || !players->is_array() || desc == j.cend() || !desc->is_string()) return State::Failed;
    const int known = J::BoolPresent(j, "names_known");
    d.namesKnown = known != 0;    // absent reads as known: a host that said nothing is not "never said"
    d.namesHidden = J::BoolPresent(j, "names_hidden") == 1;
    d.desc = J::ShownText(J::StrN(j, "desc", kDescBytes));
    d.players.clear();
    for (const auto& e : *players) {
        if (d.players.size() >= kMaxPlayers) break;
        if (!e.is_object()) continue;
        Player p;
        p.nick = J::ShownText(J::StrN(e, "n", kNickBytes));
        p.host = J::Bool(e, "h");
        if (p.nick.empty() && !p.host) continue;   // a guest with no name has nothing to show; the host is drawn as the lobby
        p.seconds = J::IntClamped(e, "s", 0, kMaxSeconds);
        d.players.push_back(std::move(p));
    }
    return State::Ready;
}

// Land an answer for the pair, if the cache it was asked under still stands.
void Land(const std::string& master, const std::string& id, uint64_t epoch, State st, Detail* got) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (epoch != g_epoch) return;
    Entry* e = FindLocked(master, id);
    if (!e) return;
    e->inFlight = false;
    e->atMs = NowMs();
    e->d.refreshing = false;
    ++e->answers;
    // A refresh that failed or was rate-limited leaves the players the pane already shows; only the first ask's failure is a
    // failure shown. "Gone" and "old master" are answers about the lobby and the master, and replace what was held.
    const bool keepHeld = e->d.state == State::Ready && (st == State::Failed || st == State::TooMany);
    if (!keepHeld) {
        if (st == State::Ready && got) {
            e->d = std::move(*got);
        } else {
            e->d = Detail{};
        }
        e->d.state = st;
    }
    g_generation.fetch_add(1, std::memory_order_release);
}

// A worker's body. No nick or description is logged: they are a stranger's text.
void Work(std::string master, std::string id, uint64_t epoch) {
    try {
        Detail d;
        const http::Response resp = http::Request({"lobby detail"}, master, "/v1/lobby", "POST", [&] {
            J::Json b;
            b["id"] = id;
            return J::Dump(b);
        }(), {kTimeoutMs, kBodyCap});
        const State st = Interpret(resp, d);
        Land(master, id, epoch, st, &d);
        UE_LOGI("lobby: detail answer %s", StateName(st));
    } catch (...) {
        Land(master, id, epoch, State::Failed, nullptr);
    }
}

}  // namespace

void RequestDetail(const std::string& masterUrl, const std::string& lobbyId) {
    if (masterUrl.empty() || lobbyId.empty()) return;
    uint64_t epoch = 0;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const int64_t now = NowMs();
        Entry* e = FindLocked(masterUrl, lobbyId);
        if (e) {
            if (e->inFlight || (e->atMs != 0 && now - e->atMs < kFreshMs)) return;
        } else {
            if (g_entries.size() >= kMaxEntries) {
                // The oldest held answer goes; one still in flight is not dropped from under its worker.
                auto oldest = g_entries.end();
                for (auto it = g_entries.begin(); it != g_entries.end(); ++it)
                    if (!it->inFlight && (oldest == g_entries.end() || it->atMs < oldest->atMs)) oldest = it;
                if (oldest == g_entries.end()) return;
                g_entries.erase(oldest);
            }
            g_entries.emplace_back();
            e = &g_entries.back();
            e->master = masterUrl;
            e->id = lobbyId;
        }
        e->inFlight = true;
        // A re-ask keeps what the pane shows (an answer, or the last ask's failure) and marks it refreshing; only an
        // entry that never had an answer reads Loading.
        if (e->answers > 0) e->d.refreshing = true;
        else e->d.state = State::Loading;
        epoch = g_epoch;
    }
    try {
        std::thread(Work, masterUrl, lobbyId, epoch).detach();
    } catch (...) {
        Land(masterUrl, lobbyId, epoch, State::Failed, nullptr);
    }
}

Detail CopyDetail(const std::string& masterUrl, const std::string& lobbyId) {
    std::lock_guard<std::mutex> lk(g_mu);
    const Entry* e = FindLocked(masterUrl, lobbyId);
    if (!e) return Detail{};
    Detail d = e->d;
    d.answers = e->answers;
    return d;
}

void ClearDetails() {
    std::lock_guard<std::mutex> lk(g_mu);
    g_entries.clear();
    ++g_epoch;
    g_generation.fetch_add(1, std::memory_order_release);
}

uint64_t Generation() { return g_generation.load(std::memory_order_acquire); }

}  // namespace coop::net::lobby_detail
