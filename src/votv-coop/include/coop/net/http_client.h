// coop/net/http_client.h -- a tiny synchronous HTTP/1.1 client (WinHTTP).
//
// Used by the master-server lobby plane (lobby_client GET /v1/lobbies + POST
// /v1/join, lobby_announcer POST /v1/host + /v1/heartbeat + /v1/leave) and by the
// model catalog's GETs (coop/model_catalog). WinHTTP ships with Windows -- no new
// dependency (RULE 3 standalone). The design's eventual WinHTTP-WebSocket signaling
// transport will reuse the same substrate.
//
// SYNCHRONOUS + BLOCKING: every call self-contains a WinHttpOpen..close (no shared
// handle -> thread-safe by construction). Callers MUST run requests on a worker
// thread, never the game/render thread -- a network round-trip would stall a frame.
// lobby_client / lobby_announcer own those worker threads.
//
// Plain HTTP only (the master listens on a spare port; the wss://:443 fronting is a
// later transport change). No proxy (a direct VPS/LAN IP must not be routed through
// a system proxy).

#pragma once

#include "coop/net/online_services.h"

#include <atomic>
#include <cstddef>
#include <string>

namespace coop::net::http {

// How much of a response body is read when the caller names no cap: a master answer is small, so a
// rogue endpoint cannot grow our buffer without bound.
inline constexpr size_t kDefaultBodyCap = 1u << 20;

struct Response {
    bool ok = false;     // transport-level success (got an HTTP response and read it to its end or to the cap)
    int status = 0;      // HTTP status code (200, 404, 429, ...); 0 if !ok
    std::string body;    // response body
    std::string etag;    // the answer's ETag; empty when none, or not printable ASCII of at most 128 bytes
    bool complete = false;  // false for a body cut at the cap, or shorter than a Content-Length given and not unpacked
};

// How one request is made.
struct Options {
    int timeoutMs = 0;                   // bounds resolve, connect, send and receive each; 0 leaves WinHTTP's own
    size_t bodyCap = kDefaultBodyCap;    // the response body read at most; bytes past it are dropped and it is not complete
    bool followRedirects = true;         // false answers a 3xx as the status it is, never re-sending the body to the
                                         // place it names (a request that carries a secret)
    std::string etag;                    // sent as If-None-Match; nothing when empty or not printable ASCII of at most 128 bytes
    bool unpack = false;                 // gzip and deflate are asked for and undone; the cap counts unpacked bytes
    int totalMs = 0;                     // a bound on the whole request, asked between reads; 0: none
    const std::atomic<bool>* stop = nullptr;  // raised: the request ends as a failure, asked between reads
};

// One request. `contact` names the caller and says whether a running session owns the request: the
// backstop refuses a contact whose address is the Public slot's while the online-services switch is
// off (coop/net/online_services.h). `hostPort` is "host:port" (an optional "http://" prefix is stripped);
// `path` begins with '/'. `method` is "GET" or "POST". For POST, `body` is the JSON
// payload (Content-Type: application/json); for GET pass an empty body. `options` bounds the
// request; a caller whose answer can be larger than a master's usual one names its own cap.
// Never throws; on any failure returns {ok=false}.
Response Request(const online_services::Contact& contact, const std::string& hostPort,
                 const std::string& path, const char* method, const std::string& body, const Options& options);

// Whether `host` (as Request splits it from a host:port) is a loopback IP literal: 127.0.0.1, ::1 or [::1]. A name is not
// one, not even localhost, since a name resolves where the machine's resolver says.
bool IsLoopbackLiteral(const std::string& host);

// Whether `hostPort` names an explicit http:// address whose host is not a loopback literal: a request to it would cross the
// network in clear. False for a TLS address (schemeless or https://) and for one Request would refuse.
bool IsCleartextOffLoopback(const std::string& hostPort);

// The host part of `hostPort` as Request extracts it (the same extractor), in the form the master
// compares: ASCII lower-cased, port, scheme, login and one trailing dot stripped, IPv6 brackets
// kept. Empty when Request would refuse the string or the host is not ASCII. The rules and their
// cases are shared with the master (server/tests/vectors/master_names.json).
std::string HostName(const std::string& hostPort);

// Convenience wrappers.
inline Response Get(const online_services::Contact& contact, const std::string& hostPort,
                    const std::string& path, int timeoutMs, size_t bodyCap = kDefaultBodyCap) {
    return Request(contact, hostPort, path, "GET", std::string(), {timeoutMs, bodyCap});
}
inline Response Post(const online_services::Contact& contact, const std::string& hostPort,
                     const std::string& path, const std::string& body, int timeoutMs) {
    return Request(contact, hostPort, path, "POST", body, {timeoutMs});
}
inline Response PostNoRedirect(const online_services::Contact& contact, const std::string& hostPort,
                               const std::string& path, const std::string& body, int timeoutMs) {
    return Request(contact, hostPort, path, "POST", body, {timeoutMs, kDefaultBodyCap, /*followRedirects=*/false});
}

}  // namespace coop::net::http
