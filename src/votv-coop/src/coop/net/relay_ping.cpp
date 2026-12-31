// coop/net/relay_ping.cpp -- see coop/net/relay_ping.h.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>   // before windows.h
#include <ws2tcpip.h>

#include "coop/net/relay_ping.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
#include <utility>

namespace coop::net::relay_ping {
namespace {

constexpr uint8_t kMagic[4] = {0x21, 0x12, 0xA4, 0x42};  // RFC 5389's magic cookie
constexpr int kStopPollMs = 20;

// A decimal number of at most `max`, with no sign, space or leading zero.
bool Number(const std::string& s, uint32_t max, uint32_t& out) {
    if (s.empty() || s.size() > 5 || (s.size() > 1 && s[0] == '0')) return false;
    uint32_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<uint32_t>(c - '0');
    }
    out = v;
    return v <= max;
}

bool IdShape(const std::string& id) {
    if (id.empty() || id.size() > kMaxIdLen) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}

}  // namespace

std::vector<Relay> Accept(const std::vector<Relay>& sent) {
    std::vector<Relay> out;
    for (const Relay& r : sent) {
        if (out.size() == kMaxRelays) break;
        if (IdShape(r.id)) out.push_back(r);
    }
    return out;
}

std::optional<Endpoint> Measurable(const std::string& address, bool masterLoopback) {
    const size_t colon = address.rfind(':');
    if (colon == std::string::npos) return std::nullopt;
    uint32_t port = 0;
    if (!Number(address.substr(colon + 1), 65535, port) || port == 0) return std::nullopt;
    const std::string host = address.substr(0, colon);
    uint32_t ip = 0;
    size_t at = 0;
    for (int part = 0; part < 4; ++part) {
        const size_t dot = part < 3 ? host.find('.', at) : host.size();
        uint32_t byte = 0;
        if (dot == std::string::npos || !Number(host.substr(at, dot - at), 255, byte)) return std::nullopt;
        ip = (ip << 8) | byte;
        at = dot + 1;
    }
    const auto in = [ip](uint32_t net, int bits) { return (ip >> (32 - bits)) == (net >> (32 - bits)); };
    // Never: "this network", carrier-grade NAT, link-local, and multicast and above.
    if (in(0x00000000, 8) || in(0x64400000, 10) || in(0xA9FE0000, 16) || ip >= 0xE0000000) return std::nullopt;
    const bool ownSide = in(0x7F000000, 8) || in(0x0A000000, 8) || in(0xAC100000, 12) || in(0xC0A80000, 16);
    if (ownSide && !masterLoopback) return std::nullopt;
    return Endpoint{ip, static_cast<uint16_t>(port)};
}

std::array<uint8_t, 20> BindingRequest(const TxId& id) {
    std::array<uint8_t, 20> out{};  // the length field stays zero: no attributes
    out[1] = 0x01;                  // Binding request
    std::memcpy(out.data() + 4, kMagic, sizeof(kMagic));
    std::memcpy(out.data() + 8, id.data(), id.size());
    return out;
}

bool IsBindingAnswer(const uint8_t* data, size_t len, const TxId& id) {
    if (len < 20 || data[0] != 0x01 || (data[1] != 0x01 && data[1] != 0x11)) return false;
    return std::memcmp(data + 4, kMagic, sizeof(kMagic)) == 0 && std::memcmp(data + 8, id.data(), id.size()) == 0;
}

Matcher::Matcher(std::vector<std::optional<Endpoint>> targets) : targets_(std::move(targets)), least_(targets_.size()) {}

void Matcher::Sent(size_t relay, const TxId& id, int atMs) {
    if (relay < targets_.size() && targets_[relay]) requests_.push_back(Request{relay, id, atMs});
}

void Matcher::Received(const Endpoint& from, const uint8_t* data, size_t len, int atMs) {
    for (Request& r : requests_) {
        if (r.answered || !(*targets_[r.relay] == from) || !IsBindingAnswer(data, len, r.id)) continue;
        r.answered = true;
        ++answered_;
        const int ms = std::max(0, atMs - r.sentMs);
        if (!least_[r.relay] || ms < *least_[r.relay]) least_[r.relay] = ms;
        return;
    }
}

bool Matcher::Complete() const {
    const size_t pinged = static_cast<size_t>(
        std::count_if(targets_.begin(), targets_.end(), [](const std::optional<Endpoint>& t) { return t.has_value(); }));
    return answered_ == pinged * static_cast<size_t>(kRounds);
}

Result Measure(const std::vector<Relay>& relays, bool masterLoopback, const std::function<bool()>& stop) {
    Result out;
    out.ms.resize(relays.size());
    std::vector<std::optional<Endpoint>> targets;
    for (const Relay& r : relays) targets.push_back(Measurable(r.address, masterLoopback));
    if (std::none_of(targets.begin(), targets.end(), [](const std::optional<Endpoint>& t) { return t.has_value(); }))
        return out;

    WSADATA wsa{};
    if (::WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return out;
    const SOCKET sock = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        ::WSACleanup();
        return out;
    }
    u_long nonblocking = 1;
    ::ioctlsocket(sock, FIONBIO, &nonblocking);

    Matcher matcher(targets);
    std::random_device random;
    const auto began = std::chrono::steady_clock::now();
    const auto elapsed = [began] {
        return static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count());
    };
    int round = 0;
    for (;;) {
        if (stop && stop()) {
            out.stopped = true;
            break;
        }
        const int now = elapsed();
        if (now >= kTotalMs) break;
        if (round < kRounds && now >= round * kRoundGapMs) {
            for (size_t i = 0; i < targets.size(); ++i) {
                if (!targets[i]) continue;
                TxId id;
                for (uint8_t& b : id) b = static_cast<uint8_t>(random());
                const std::array<uint8_t, 20> request = BindingRequest(id);
                sockaddr_in to{};
                to.sin_family = AF_INET;
                to.sin_addr.s_addr = htonl(targets[i]->ip);
                to.sin_port = htons(targets[i]->port);
                matcher.Sent(i, id, elapsed());
                ::sendto(sock, reinterpret_cast<const char*>(request.data()), static_cast<int>(request.size()), 0,
                         reinterpret_cast<const sockaddr*>(&to), sizeof(to));
            }
            ++round;
            continue;
        }
        if (matcher.Complete()) break;
        int wait = std::min(kStopPollMs, kTotalMs - now);
        if (round < kRounds) wait = std::min(wait, round * kRoundGapMs - now);
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(sock, &readable);
        timeval tv{0, wait * 1000};
        if (::select(0, &readable, nullptr, nullptr, &tv) <= 0) continue;
        uint8_t buf[1500];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        const int n = ::recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from),
                                 &fromLen);
        // A receive error is passed over: one dead port answers with a reset (10054) that says nothing of the others.
        if (n > 0)
            matcher.Received(Endpoint{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)}, buf, static_cast<size_t>(n),
                             elapsed());
    }
    ::closesocket(sock);
    ::WSACleanup();
    out.ms = matcher.Least();
    out.tookMs = elapsed();
    return out;
}

}  // namespace coop::net::relay_ping
