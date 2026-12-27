// coop/net/lobby_find.cpp -- see coop/net/lobby_find.h.

#include "coop/net/lobby_find.h"

#include "coop/net/http_client.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "json_util.h"  // internal, co-located in src/coop/net/
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <utility>

namespace coop::net::lobby_find {
namespace {

namespace J = coop::net::jsonu;

constexpr size_t kBodyCap = 16 * 1024;   // twenty 64-byte ids and the framing
constexpr int kTimeoutMs = 8000;
constexpr size_t kMaxIds = 20;           // the master's own cap on hits
constexpr size_t kIdBytes = 64;

std::mutex g_mu;
Result g_result;        // guarded by g_mu
uint64_t g_seq = 0;     // the search the slot waits on; bumped by every Search and by ClearFind
// The worker the newest search started, while it is out: the same query asked again while it is out is answered by it
// (as lobby_detail's in-flight entry), so repeated presses of Enter cost one thread. Guarded by g_mu.
struct Flight {
    bool active = false;
    uint64_t seq = 0;
    std::string key;    // master and prepared query
};
Flight g_flight;
std::atomic<uint64_t> g_generation{0};   // bumped under g_mu where an answer lands and where the search is cleared

const char* StateName(State s) {
    switch (s) {
        case State::Idle: return "idle";
        case State::TooShort: return "too short";
        case State::Searching: return "searching";
        case State::Ready: return "ready";
        case State::BadQuery: return "bad query";
        case State::TooMany: return "too many asks";
        case State::OldMaster: return "old master";
        case State::Failed: return "failed";
    }
    return "?";
}

bool IsSpace(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000 || c == 0x00A0; }

// The query as it is sent: filtered like a name, trimmed, cut to kMaxChars characters (a surrogate pair is one).
// `chars` is the length in characters of what is returned.
std::string Prepare(const std::string& raw, size_t& chars) {
    chars = 0;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(raw.data(), raw.size(), &wide)) return std::string();
    wide = coop::text::FilterNameChars(wide);
    size_t b = 0, e = wide.size();
    while (b < e && IsSpace(wide[b])) ++b;
    while (e > b && IsSpace(wide[e - 1])) --e;
    std::wstring cut;
    for (size_t i = b; i < e; ++i) {
        const bool low = wide[i] >= 0xDC00 && wide[i] <= 0xDFFF;   // the second half of a pair is no new character
        if (!low) {
            if (chars >= kMaxChars) break;
            ++chars;
        }
        cut.push_back(wide[i]);
    }
    return coop::text::ToUtf8(cut);
}

bool LongEnough(size_t chars) { return chars >= kMinChars; }

State Interpret(const http::Response& resp, Result& out) {
    if (!resp.ok) return State::Failed;
    if (resp.status == 429) return State::TooMany;
    J::Json j;
    if (resp.status == 404) return J::IsOldMasterNotFound(resp) ? State::OldMaster : State::Failed;
    if (resp.status == 400) return (J::ParseObject(resp.body, j) && J::Str(j, "error") == "bad_query") ? State::BadQuery : State::Failed;
    if (resp.status != 200 || !J::ParseObject(resp.body, j)) return State::Failed;
    const auto ids = j.find("ids");
    if (ids == j.cend() || !ids->is_array()) return State::Failed;
    for (const auto& e : *ids) {
        if (out.ids.size() >= kMaxIds) break;
        if (!e.is_string()) continue;
        std::string id = e.get<std::string>();
        if (id.empty() || id.size() > kIdBytes) continue;
        out.ids.push_back(std::move(id));
    }
    out.more = J::Bool(j, "more");
    return State::Ready;
}

void Land(uint64_t seq, State st, Result* got) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_flight.seq == seq) g_flight.active = false;   // the newest worker ended, whatever it landed
    if (seq != g_seq) return;   // a newer search, or a cleared one: this answer is for nothing shown
    g_result = (st == State::Ready && got) ? std::move(*got) : Result{};
    g_result.state = st;
    g_generation.fetch_add(1, std::memory_order_release);
}

// A worker's body. The query is the player's typing and is not logged.
void Work(std::string master, std::string body, uint64_t seq) {
    try {
        Result r;
        const http::Response resp = http::Request({"find"}, master, "/v1/find", "POST", body, {kTimeoutMs, kBodyCap});
        const State st = Interpret(resp, r);
        Land(seq, st, &r);
        UE_LOGI("lobby: find answer %s", StateName(st));
    } catch (...) {
        Land(seq, State::Failed, nullptr);
    }
}

}  // namespace

bool Askable(const std::string& query) {
    size_t chars = 0;
    Prepare(query, chars);
    return LongEnough(chars);
}

void Search(const std::string& masterUrl, const std::string& query) {
    size_t chars = 0;
    const std::string q = Prepare(query, chars);
    uint64_t seq;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const bool askable = !masterUrl.empty() && LongEnough(chars);
        const std::string key = masterUrl + '\n' + q;
        // The same search already out, and still the one the slot waits on: it answers this press too.
        if (askable && g_flight.active && g_flight.seq == g_seq && g_flight.key == key) return;
        seq = ++g_seq;
        g_result = Result{};
        if (!askable) {
            // No master to ask is a failed search, not a short query.
            g_result.state = masterUrl.empty() ? State::Failed : State::TooShort;
            return;
        }
        g_result.state = State::Searching;
        g_flight = Flight{true, seq, key};
    }
    J::Json b;
    b["nick"] = q;
    try {
        std::thread(Work, masterUrl, J::Dump(b), seq).detach();
    } catch (...) {
        Land(seq, State::Failed, nullptr);
    }
}

Result CopyFind() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_result;
}

void ClearFind() {
    std::lock_guard<std::mutex> lk(g_mu);
    ++g_seq;
    g_result = Result{};
    g_generation.fetch_add(1, std::memory_order_release);
}

uint64_t Generation() { return g_generation.load(std::memory_order_acquire); }

}  // namespace coop::net::lobby_find
