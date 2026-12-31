// coop/net/lobby_request.cpp -- see coop/net/lobby_request.h.

#include "coop/net/lobby_request.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/http_client.h"
#include "json_util.h"  // internal, co-located in src/coop/net/ (not a public API header)
#include "ue_wrap/core/log.h"

#include <atomic>
#include <mutex>

namespace coop::net::lobby {
namespace {

namespace J = coop::net::jsonu;

// How many requests carried a join code or its tag to a cleartext master off this machine (CodeFieldsSentToCleartext).
std::atomic<uint32_t> g_codeToCleartext{0};

// The field names of the last create ("host") and the last beat ("beat") this process sent, as NoteFields saw them; a name only, so
// a drill reads what a body carried without a value reaching a log or a record.
std::mutex g_fieldsMu;
std::string g_fieldsHost;
std::string g_fieldsBeat;

}  // namespace

bool CodesAllowedFor(const std::string& masterUrl) {
    if (http::IsCleartextOffLoopback(masterUrl)) return false;
    return !(masterUrl.rfind("http://", 0) == 0 && coop::config::ResolveFlag(::coop::config_registry::rows::k2_insecure_local));
}

// The field NAMES of a request body (never a value), as one log line, and the count of those that carried a code to a master that must
// not have one. This is what a hidden row's "no names, no description" and an insecure master's "no code" are read from, in the log and
// by the drill. `lastFields` (a beat's own, kept by the caller) says a repeated set once, so a beat every 30 s is not a line every 30 s.
void NoteFields(const char* route, const std::string& masterUrl, const std::string& body, std::string* lastFields) {
    J::Json j;
    if (!J::ParseObject(body, j)) return;
    std::string names, said;   // `said` is what the record keeps: an empty description says nothing, and is not a name in it
    bool code = false;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (it.key() == "code" || it.key() == "codeTag") code = true;
        if (!names.empty()) names += ",";
        names += it.key();
        if (it.key() == "desc" && it.value().is_string() && it.value().get<std::string>().empty()) continue;
        if (!said.empty()) said += ",";
        said += it.key();
    }
    {
        std::lock_guard<std::mutex> lk(g_fieldsMu);
        if (std::string(route) == "host") g_fieldsHost = said;
        else if (std::string(route) == "beat") g_fieldsBeat = said;
    }
    if (code && !CodesAllowedFor(masterUrl)) {
        g_codeToCleartext.fetch_add(1, std::memory_order_relaxed);
        UE_LOGE("lobby: a %s request carried a join code to a cleartext master off this machine", route);
    }
    if (names.empty()) return;   // the challenge's "{}": nothing to name
    if (lastFields) {
        if (*lastFields == names) return;
        *lastFields = names;
    }
    UE_LOGI("lobby: sent %s fields: %s", route, names.c_str());
}

uint32_t CodeFieldsSentToCleartext() { return g_codeToCleartext.load(std::memory_order_relaxed); }

std::string SentFieldNames(const std::string& route) {
    std::lock_guard<std::mutex> lk(g_fieldsMu);
    return route == "host" ? g_fieldsHost : route == "beat" ? g_fieldsBeat : std::string();
}

void ClearSentFields(const std::string& route) {
    std::lock_guard<std::mutex> lk(g_fieldsMu);
    (route == "host" ? g_fieldsHost : g_fieldsBeat).clear();
}

}  // namespace coop::net::lobby
