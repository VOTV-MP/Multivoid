// coop/net/json_util.h -- exception-free nlohmann accessors for the master plane.
//
// INTERNAL to the lobby plane: include ONLY from .cpp files that parse master responses
// (lobby_client.cpp, lobby_announcer.cpp, lobby_detail.cpp, lobby_find.cpp). It pulls in the full
// nlohmann/json.hpp (large) -- keeping it out of headers keeps that compile cost localized to those TUs.
//
// The accessors never throw: they find the key, verify the JSON type, and only then extract -- a
// missing or wrong-typed field yields the default. The master is whatever URL the player is
// pointed at, so every field it returns is untrusted input.

#pragma once

#include "coop/net/http_client.h"
#include "coop/net/turn_credential.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

#include <nlohmann/json.hpp>

#include <string>

namespace coop::net::jsonu {

using Json = nlohmann::json;

inline std::string Str(const Json& j, const char* key) {
    auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

inline int Int(const Json& j, const char* key) {
    auto it = j.find(key);
    return (it != j.end() && it->is_number_integer()) ? it->get<int>() : 0;
}

inline bool Bool(const Json& j, const char* key) {
    auto it = j.find(key);
    return (it != j.end() && it->is_boolean()) ? it->get<bool>() : false;
}

// Length-capped string: a hostile master must not hand back a multi-MB `name` the browser
// re-renders every frame, nor an oversized identity/token flowing into GNS config. Truncates to
// maxlen bytes, backing off to the start of a UTF-8 codepoint so a long non-ASCII text is cut, not
// left with a broken tail (which would fail the strict decode the name filter needs and empty it).
inline std::string StrN(const Json& j, const char* key, size_t maxlen) {
    std::string s = Str(j, key);
    if (s.size() > maxlen) {
        size_t cut = maxlen;
        // A codepoint has at most three continuation bytes (10xxxxxx) after its lead byte.
        for (int i = 0; i < 3 && cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80; ++i)
            --cut;
        s.resize(cut);
    }
    return s;
}

// A master-supplied text as the browser may draw it: through the name filter, as a stranger's name. Every text the
// master serves (a row, a detail) goes through this after its length cap. Ill-formed UTF-8 (the JSON parser already
// refuses it, so this is a backstop) draws as nothing.
inline std::string ShownText(const std::string& raw) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(raw.data(), raw.size(), &wide)) return std::string();
    return coop::text::ToUtf8(coop::text::FilterNameChars(wide));
}

// Clamped integer: a hostile master's out-of-range count/age must not narrow to garbage or a
// negative in the UI.
inline int IntClamped(const Json& j, const char* key, int lo, int hi) {
    int v = Int(j, key);
    return v < lo ? lo : (v > hi ? hi : v);
}

// A clamped integer that says whether the key was there: `absent` (outside lo..hi) when it is not, or not an
// integer. Int answers 0 for both, which a field whose 0 is a real value cannot tell from "never sent".
inline int IntPresent(const Json& j, const char* key, int lo, int hi, int absent) {
    auto it = j.find(key);
    if (it == j.end() || !it->is_number_integer()) return absent;
    const int v = it->get<int>();
    return v < lo ? lo : (v > hi ? hi : v);
}

// A boolean that says whether the key was there: -1 when it is not, or not a boolean; else 0 or 1.
inline int BoolPresent(const Json& j, const char* key) {
    auto it = j.find(key);
    return (it != j.end() && it->is_boolean()) ? (it->get<bool>() ? 1 : 0) : -1;
}

// A credential field safe to splice into GNS's comma-separated TURN lists: reject a value
// containing a comma or whitespace, which would inject an extra list element and desync the
// parallel user/pass/uri lists. Returns "" if unsafe or oversized.
inline std::string CredField(const Json& j, const char* key, size_t maxlen) {
    std::string s = StrN(j, key, maxlen);
    if (s.find(',') != std::string::npos ||
        s.find_first_of(" \t\r\n") != std::string::npos)
        return std::string();
    return s;
}

// Parse a body into an object. Returns false (and leaves out null) if the body is not valid JSON,
// not a top-level object, or nested past kMaxDepth.
//
// The depth cap is applied AT PARSE. nlohmann's parser is iterative, but the resulting value's
// DESTRUCTOR recurses one frame per nesting level -- so a deeply-nested body (`{"a":{"a":{...}}}`,
// easily within the 1 MiB byte cap) would overflow the worker thread's stack when the local Json
// goes out of scope: an UNCATCHABLE SEH crash (0xC00000FD) a hostile master could trigger on any
// browser refresh, update check or join. The parse callback DISCARDS any value past the limit, so
// the built tree can never get deep enough to overflow on destruction, and the whole body is
// rejected. Real master responses nest ~3 deep; 32 is generous headroom.
inline bool ParseObject(const std::string& body, Json& out) {
    constexpr int kMaxDepth = 32;
    bool tooDeep = false;
    auto cb = [&tooDeep](int depth, Json::parse_event_t, Json& /*parsed*/) -> bool {
        if (depth > kMaxDepth) {
            tooDeep = true;
            return false;  // prune -> the deep subtree is never built
        }
        return true;
    };
    out = Json::parse(body, cb, /*allow_exceptions=*/false);
    return !tooDeep && !out.is_discarded() && out.is_object();
}

// An unknown route on today's master answers exactly this (server/src/bin/master.rs's 404), so a proxy's or a
// captive portal's 404 is not mistaken for an old master.
inline bool IsOldMasterNotFound(const http::Response& resp) {
    Json j;
    if (resp.status != 404 || !ParseObject(resp.body, j) || j.size() != 1) return false;
    auto it = j.find("error");
    return it != j.end() && it->is_string() && it->get<std::string>() == "not found";
}

// A master that predates join codes answers a join with no `lobbyId` exactly this (server/src/lobby.rs's 400), so a join by
// code reaching it is told apart from a proxy's own 400.
inline bool IsOldMasterLobbyIdRequired(const http::Response& resp) {
    Json j;
    if (resp.status != 400 || !ParseObject(resp.body, j) || j.size() != 1) return false;
    auto it = j.find("error");
    return it != j.end() && it->is_string() && it->get<std::string>() == "lobbyId required";
}

// Serialize a body with the `replace` error handler: a string containing invalid UTF-8 (a user
// pasting odd bytes into the host-name box) yields replacement chars instead of THROWING
// json::type_error -- which, escaping a detached worker thread, would std::terminate the whole game
// process.
inline std::string Dump(const Json& j) {
    return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}

// Pull the first TURN uri out of a master `turn` block's uris[] and strip the
// "?transport=..." query, so GNS's P2P_TURN_ServerList gets a bare "turn:host:port".
// Empty if there is no usable uri.
inline std::string FirstTurnUri(const Json& turn) {
    auto it = turn.find("uris");
    if (it == turn.end() || !it->is_array() || it->empty()) return std::string();
    const auto& first = (*it)[0];
    if (!first.is_string()) return std::string();
    std::string u = first.get<std::string>();
    const size_t q = u.find('?');
    if (q != std::string::npos) u = u.substr(0, q);
    if (u.size() > 256) return std::string();
    // A comma or whitespace in the uri would desync GNS's parallel TURN lists.
    if (u.find(',') != std::string::npos ||
        u.find_first_of(" \t\r\n") != std::string::npos)
        return std::string();
    return u;
}

// A master answer's `turn` block, read the same way on every path that takes one: the first uri,
// the user and the password through the credential reader, and the stated lifetime clamped to a
// week. Empty when the answer has no block.
inline TurnCredential ParseTurnCredential(const Json& answer) {
    TurnCredential c;
    auto turn = answer.find("turn");
    if (turn == answer.end() || !turn->is_object()) return c;
    c.uri  = FirstTurnUri(*turn);
    c.user = CredField(*turn, "user", 256);
    c.pass = CredField(*turn, "pass", 256);
    c.ttlS = IntClamped(*turn, "ttl", 0, 7 * 24 * 3600);
    return c;
}

}  // namespace coop::net::jsonu
