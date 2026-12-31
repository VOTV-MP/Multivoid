// coop/net/relay_ping.h -- how long each of a master's TURN relays takes to answer this machine, measured before a lobby
// is created (coop/net/lobby_create): STUN Binding requests (RFC 5389) to each relay's own port, which coturn answers
// without a credential. The host measures and the master picks; MTA has no relay to choose, and Steam's client likewise
// measures its delay to each relay site before a route is taken (isteamnetworkingutils.h, GetPingToDataCenter).
//
// The codec, the address rule and the matcher are pure (relay_ping_selftest.cpp); Measure alone opens a socket.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace coop::net::relay_ping {

inline constexpr size_t kMaxRelays = 8;
inline constexpr size_t kMaxIdLen = 8;
inline constexpr int kRounds = 3;       // requests to each relay
inline constexpr int kRoundGapMs = 150;
inline constexpr int kTotalMs = 1000;   // what a call takes at most

// One relay as the master names it. Nothing here is trusted: see Accept and Measurable.
struct Relay {
    std::string id;       // 1 to 8 of a-z and 0-9
    std::string address;  // "host:port"
};

// Of the entries a master sent, the first kMaxRelays with a well formed id. The others are dropped before anything says or
// sends their id.
std::vector<Relay> Accept(const std::vector<Relay>& sent);

// An IPv4 address and port, host order.
struct Endpoint {
    uint32_t ip = 0;
    uint16_t port = 0;
    bool operator==(const Endpoint& o) const { return ip == o.ip && port == o.port; }
};

// `address` as an endpoint this machine may send to: a literal IPv4 with a port of 1 to 65535 that is global unicast. The
// loopback and private ranges are taken only when the master dialled is itself loopback; a DNS name never.
std::optional<Endpoint> Measurable(const std::string& address, bool masterLoopback);

using TxId = std::array<uint8_t, 12>;

// A STUN Binding request with this transaction id and no attributes.
std::array<uint8_t, 20> BindingRequest(const TxId& id);

// Whether the datagram is a Binding response (success or error) to the request with this id.
bool IsBindingAnswer(const uint8_t* data, size_t len, const TxId& id);

// Which datagram answered which request, and each relay's least round trip. One per measure.
class Matcher {
public:
    // One target per relay, in list order; none for a relay that is not pinged.
    explicit Matcher(std::vector<std::optional<Endpoint>> targets);

    void Sent(size_t relay, const TxId& id, int atMs);
    // Counted when it answers a request not yet answered and comes from the address that request went to.
    void Received(const Endpoint& from, const uint8_t* data, size_t len, int atMs);
    // Every round of every target is answered.
    bool Complete() const;
    std::vector<std::optional<int>> Least() const { return least_; }

private:
    struct Request {
        size_t relay;
        TxId id;
        int sentMs;
        bool answered = false;
    };
    std::vector<std::optional<Endpoint>> targets_;
    std::vector<Request> requests_;
    std::vector<std::optional<int>> least_;
    size_t answered_ = 0;
};

struct Result {
    std::vector<std::optional<int>> ms;  // per relay given: none for one that did not answer or was not pinged
    int tookMs = 0;
    bool stopped = false;                // `stop` said so before the measure was done
};

// Pings every measurable relay at once from one UDP socket: kRounds requests, kRoundGapMs apart, a fresh transaction id in
// each. Ends when all are answered or after kTotalMs. `stop` is asked every 20 ms. Blocking: never the game or net thread.
Result Measure(const std::vector<Relay>& relays, bool masterLoopback, const std::function<bool()>& stop);

// The id rule, the address rule, the codec and the matcher on given bytes. Once per process; true when every check passed.
bool RunSelftest();

}  // namespace coop::net::relay_ping
