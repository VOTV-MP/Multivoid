// coop/net/http_client.cpp -- see coop/net/http_client.h.

#include "coop/net/http_client.h"
#include "coop/net/endpoint_log.h"
#include "coop/net/master_slots.h"  // OriginOf: which slot made this address

#include "ue_wrap/core/log.h"

#include <windows.h>
#include <winhttp.h>

#include <cstdint>
#include <cwchar>
#include <string>

#pragma comment(lib, "winhttp.lib")

namespace coop::net::http {
namespace {

// RAII for the three WinHTTP handle kinds (all close via WinHttpCloseHandle).
struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET hh) : h(hh) {}
    ~WinHttpHandle() { if (h) ::WinHttpCloseHandle(h); }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

std::wstring Widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(),
                                        static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

// Whether `value` may stand in a header line as it is: printable ASCII, at most 128 bytes, not empty.
bool IsHeaderValue(const std::string& value) {
    if (value.empty() || value.size() > 128) return false;
    for (char c : value)
        if (c < 0x20 || c > 0x7E) return false;
    return true;
}

// The answer's ETag as IsHeaderValue allows it, else empty.
std::string ReadEtag(HINTERNET req) {
    wchar_t text[129] = {};
    DWORD bytes = sizeof(text);
    if (!::WinHttpQueryHeaders(req, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, text, &bytes, WINHTTP_NO_HEADER_INDEX))
        return std::string();
    std::string value;
    for (size_t i = 0; i < bytes / sizeof(wchar_t) && text[i] != 0; ++i) {
        if (text[i] > 0x7E) return std::string();
        value.push_back(static_cast<char>(text[i]));
    }
    return IsHeaderValue(value) ? value : std::string();
}

// The answer's Content-Length, when it gives a number.
bool ReadLength(HINTERNET req, uint64_t& out) {
    wchar_t text[32] = {};
    DWORD bytes = sizeof(text);
    if (!::WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, text, &bytes,
                               WINHTTP_NO_HEADER_INDEX))
        return false;
    wchar_t* end = nullptr;
    out = std::wcstoull(text, &end, 10);
    return end != text && *end == 0;
}

// Split "host:port" into host + numeric port, and decide TLS.
//
// URL grammar (Tier B): SCHEMELESS = SECURE. A bare "host:port" is TLS, so the
// compiled-in official masters get TLS without carrying a scheme. "https://" is
// explicit TLS; "http://" is an explicit cleartext DOWNGRADE, which exists only for
// a self-hoster running their own master without a certificate -- it is never used
// against an official master.
//
// Returns false if the port is missing/out of range (the master URL must carry an
// explicit port -- it lives on a spare port, never the default :80/:443).
bool SplitHostPort(const std::string& in, std::string& host, uint16_t& port, bool& secure) {
    std::string s = in;
    secure = true;  // schemeless default
    const size_t scheme = s.find("://");
    if (scheme != std::string::npos) {
        std::string proto = s.substr(0, scheme);
        for (char& c : proto) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (proto == "http") secure = false;
        else if (proto != "https") {
            UE_LOGW("http: unknown scheme '%s://' -- treating as secure", proto.c_str());
        }
        s = s.substr(scheme + 3);
    }
    // strip any trailing path the caller accidentally included
    const size_t slash = s.find('/');
    if (slash != std::string::npos) s = s.substr(0, slash);
    const size_t colon = s.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= s.size()) return false;
    host = s.substr(0, colon);
    const unsigned long raw = std::strtoul(s.c_str() + colon + 1, nullptr, 10);
    if (raw == 0 || raw > 65535) return false;
    port = static_cast<uint16_t>(raw);
    return true;
}

}  // namespace

bool IsLoopbackLiteral(const std::string& host) {
    return host == "127.0.0.1" || host == "::1" || host == "[::1]";
}

bool IsCleartextOffLoopback(const std::string& hostPort) {
    std::string host;
    uint16_t port = 0;
    bool secure = true;
    if (!SplitHostPort(hostPort, host, port, secure)) return false;
    return !secure && !IsLoopbackLiteral(host);
}

// The name a lobby proof is signed for, by the rules of the master's canon_host_name
// (server/src/common.rs), whose cases server/tests/vectors/master_names.json holds for both sides:
// the host Request dials, a login ("name@") dropped, one trailing dot dropped, ASCII lower-cased.
// A host holding a non-ASCII byte has no name: the master compares ASCII only, so the proof for it
// could never match.
std::string HostName(const std::string& hostPort) {
    std::string host;
    uint16_t port = 0;
    bool secure = true;
    if (!SplitHostPort(hostPort, host, port, secure)) return std::string();
    for (char c : host)
        if (static_cast<unsigned char>(c) >= 0x80) return std::string();
    const size_t at = host.rfind('@');
    if (at != std::string::npos) host.erase(0, at + 1);
    if (!host.empty() && host.back() == '.') host.pop_back();
    for (char& c : host) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return host;
}

Response Request(const online_services::Contact& contact, const std::string& hostPort,
                 const std::string& path, const char* method, const std::string& body, const Options& options) {
    Response out;
    const int timeoutMs = options.timeoutMs;
    const size_t bodyCap = options.bodyCap;
    const ULONGLONG started = ::GetTickCount64();
    // The caller's stop or the total bound: asked before the send and between the reads.
    const auto over = [&options, started] {
        return (options.stop && options.stop->load()) ||
               (options.totalMs > 0 && ::GetTickCount64() - started > static_cast<ULONGLONG>(options.totalMs));
    };

    std::string host;
    uint16_t port = 0;
    bool secure = true;
    if (!SplitHostPort(hostPort, host, port, secure)) {
        UE_LOGW("http: bad host:port '%s'", endpoint_log::LogEndpoint(hostPort).c_str());
        return out;
    }
    // The backstop: a caller that reaches here with the Public slot's address while the switch is off
    // failed to stop earlier. Refused before any socket or DNS work.
    if (!online_services::MayContact(master_slots::OriginOf(hostPort), contact)) return out;

    WinHttpHandle session(::WinHttpOpen(L"multivoid/0.9.0n",
                                        WINHTTP_ACCESS_TYPE_NO_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return out;

    if (timeoutMs > 0) {
        ::WinHttpSetTimeouts(session.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    }

    const std::wstring whost = Widen(host);
    WinHttpHandle conn(::WinHttpConnect(session.h, whost.c_str(), port, 0));
    if (!conn) return out;

    const std::wstring wpath = Widen(path.empty() ? "/" : path);
    const std::wstring wmethod = Widen(method);
    // WINHTTP_FLAG_SECURE turns on TLS with WinHTTP's DEFAULT validation: the
    // server chain is verified against the Windows root store and the hostname is
    // checked. There is deliberately NO certificate pinning and no
    // SECURITY_FLAG_IGNORE_* relaxation anywhere -- a Let's Encrypt rotation is
    // then a non-event, and a MITM or a wrong-name endpoint fails the request
    // rather than silently succeeding.
    WinHttpHandle req(::WinHttpOpenRequest(conn.h, wmethod.c_str(), wpath.c_str(),
                                           nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           secure ? WINHTTP_FLAG_SECURE : 0));
    if (!req) return out;

    if (!options.followRedirects) {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!::WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy))) return out;
    }
    if (options.unpack) {
        DWORD kinds = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        if (!::WinHttpSetOption(req.h, WINHTTP_OPTION_DECOMPRESSION, &kinds, sizeof(kinds))) return out;
    }

    std::wstring headers;
    if (body.size()) headers += L"Content-Type: application/json\r\n";
    if (IsHeaderValue(options.etag)) headers += L"If-None-Match: " + Widen(options.etag) + L"\r\n";

    if (over()) return out;
    if (!::WinHttpSendRequest(req.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                              headers.empty() ? 0 : static_cast<DWORD>(-1L),
                              body.size() ? const_cast<char*>(body.data()) : WINHTTP_NO_REQUEST_DATA,
                              static_cast<DWORD>(body.size()),
                              static_cast<DWORD>(body.size()), 0)) {
        // Name a TLS failure explicitly. Without this a certificate problem is
        // indistinguishable from "server down" in the log, and the operator
        // chases the wrong thing (the endpoint answers fine over plaintext).
        const DWORD err = ::GetLastError();
        if (err == ERROR_WINHTTP_SECURE_FAILURE) {
            UE_LOGW("http: TLS validation FAILED for %s (untrusted/expired cert, or the "
                    "name does not match -- an IP address never matches a certificate)",
                    endpoint_log::LogEndpoint(host).c_str());
        } else if (secure && err == ERROR_WINHTTP_CANNOT_CONNECT) {
            UE_LOGW("http: cannot connect to %s -- is the TLS port right?",
                    endpoint_log::LogEndpoint(
                        endpoint_log::JoinHostPort(host, std::to_string(port))).c_str());
        }
        return out;
    }
    // The wait for the headers has a bound of its own, 90 s unless told: a site that trickles them would hold the thread.
    if (options.totalMs > 0) {
        DWORD waitMs = static_cast<DWORD>(options.totalMs);
        ::WinHttpSetOption(req.h, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &waitMs, sizeof(waitMs));
    }
    if (!::WinHttpReceiveResponse(req.h, nullptr)) return out;

    // Status code.
    DWORD status = 0, statusLen = sizeof(status);
    if (!::WinHttpQueryHeaders(req.h,
                               WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusLen,
                               WINHTTP_NO_HEADER_INDEX)) {
        return out;
    }
    out.status = static_cast<int>(status);
    out.etag = ReadEtag(req.h);

    // Body (bounded read loop), capped at the caller's `bodyCap` so a rogue endpoint can't grow
    // our buffer without bound.
    bool cut = false;
    for (;;) {
        if (over()) return out;  // partial -> !ok
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(req.h, &avail)) return out;  // partial -> !ok
        if (avail == 0) break;
        size_t chunk = avail;
        if (out.body.size() + chunk > bodyCap) chunk = bodyCap - out.body.size();
        if (chunk == 0) {
            UE_LOGW("http: response body exceeded the %zu-byte cap", bodyCap);
            cut = true;
            break;
        }
        const size_t base = out.body.size();
        out.body.resize(base + chunk);
        DWORD read = 0;
        if (!::WinHttpReadData(req.h, &out.body[base], static_cast<DWORD>(chunk), &read)) {
            return out;
        }
        out.body.resize(base + read);
        if (read == 0) break;
    }

    // A 204, a 304 and the answer to a HEAD carry no body, whatever length they name; an unpacked body is not the length sent.
    uint64_t length = 0;
    const bool hasBody = out.status != 204 && out.status != 304 && wmethod != L"HEAD";
    const bool shortOf = hasBody && !options.unpack && ReadLength(req.h, length) && out.body.size() < length;
    out.complete = !cut && !shortOf;
    out.ok = true;
    return out;
}

}  // namespace coop::net::http
