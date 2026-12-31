// coop/net/relay_ping_selftest.cpp -- relay_ping's pure rules on given values, run once per process (shape:
// coop/net/beat_gap_selftest.cpp). A rig run pings fake relays on this machine only, so what a public address, a forged
// answer or a hostile list is judged as is asserted here.

#include "coop/net/relay_ping.h"

#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::net::relay_ping {
namespace {

// The answer a STUN server gives `request`, with the type's second byte and nothing after the header.
std::array<uint8_t, 20> Reply(const std::array<uint8_t, 20>& request, uint8_t type) {
    std::array<uint8_t, 20> out = request;
    out[0] = 0x01;
    out[1] = type;
    return out;
}

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const std::string& what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("relay_ping selftest FAIL: %s", what.c_str());
    };

    // The list: a well formed id only, at most eight.
    const std::vector<Relay> sent = {{"us", "a"},       {"", "b"},        {"EU", "c"},   {"ninechars", "d"},
                                     {"e-u", "e"},      {"eu\n", "f"},    {"eu2", "g"},  {"12345678", "h"}};
    const std::vector<Relay> kept = Accept(sent);
    check(kept.size() == 3 && kept[0].id == "us" && kept[1].id == "eu2" && kept[2].id == "12345678", "the ids kept");
    check(Accept(std::vector<Relay>(20, Relay{"a", "b"})).size() == kMaxRelays, "at most eight entries");

    // The address rule, with a public master.
    for (const char* a : {"1.2.3.4:3478", "93.184.216.34:1", "172.32.0.1:3478", "100.128.0.1:3478", "223.255.255.255:65535"})
        check(Measurable(a, false).has_value(), std::string("a public address: ") + a);
    for (const char* a : {"0.1.2.3:3478", "10.0.0.1:3478", "100.64.0.1:3478", "100.127.255.255:3478", "127.0.0.1:3478",
                          "169.254.1.1:3478", "172.16.0.1:3478", "172.31.255.255:3478", "192.168.1.1:3478",
                          "224.0.0.1:3478", "255.255.255.255:3478", "relay.example:3478", "1.2.3:3478",
                          "1.2.3.4.5:3478", "1.2.3.256:3478", "01.2.3.4:3478", "1.2.3.4", "1.2.3.4:0",
                          "1.2.3.4:65536", "1.2.3.4:34 78", "[::1]:3478", ""})
        check(!Measurable(a, false).has_value(), std::string("not for a public master: ") + a);
    // A loopback master (a rig, a self-test of one's own box) may name this machine's side of the network.
    for (const char* a : {"127.0.0.1:3478", "10.0.0.1:3478", "172.16.0.1:3478", "192.168.1.1:3478"})
        check(Measurable(a, true).has_value(), std::string("for a loopback master: ") + a);
    for (const char* a : {"0.1.2.3:3478", "100.64.0.1:3478", "169.254.1.1:3478", "224.0.0.1:3478", "relay.example:3478"})
        check(!Measurable(a, true).has_value(), std::string("not for a loopback master either: ") + a);
    const auto ep = Measurable("1.2.3.4:3478", false);
    check(ep && ep->ip == 0x01020304u && ep->port == 3478, "the endpoint read");

    // The codec.
    const TxId one{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const TxId two{12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1};
    const auto request = BindingRequest(one);
    const std::array<uint8_t, 20> wire{0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    check(request == wire, "the request's bytes");
    const auto ok = Reply(request, 0x01);
    check(IsBindingAnswer(ok.data(), ok.size(), one), "a success response");
    check(IsBindingAnswer(Reply(request, 0x11).data(), 20, one), "an error response is an answer too");
    check(!IsBindingAnswer(request.data(), request.size(), one), "our own request is not an answer");
    check(!IsBindingAnswer(ok.data(), 19, one), "a short datagram");
    check(!IsBindingAnswer(ok.data(), ok.size(), two), "another transaction");
    auto noCookie = ok;
    noCookie[4] = 0;
    check(!IsBindingAnswer(noCookie.data(), noCookie.size(), one), "no magic cookie");

    // The matcher: by id and source address, each request once, the least time per relay.
    const Endpoint a{0x01020304u, 3478}, b{0x05060708u, 3478}, stranger{0x09090909u, 3478};
    Matcher m({a, b, std::nullopt});
    const auto feed = [&m](const Endpoint& from, const TxId& id, int at) {
        const auto reply = Reply(BindingRequest(id), 0x01);
        m.Received(from, reply.data(), reply.size(), at);
    };
    std::vector<TxId> ids;
    for (uint8_t i = 0; i < 6; ++i) ids.push_back(TxId{i});
    for (int round = 0; round < kRounds; ++round) {
        m.Sent(0, ids[round * 2], round * kRoundGapMs);
        m.Sent(1, ids[round * 2 + 1], round * kRoundGapMs);
    }
    feed(stranger, ids[0], 10);
    feed(b, ids[0], 10);
    feed(Endpoint{a.ip, 3479}, ids[0], 10);
    check(!m.Least()[0], "an answer from another address or port is not counted");
    feed(a, ids[0], 90);
    feed(a, ids[0], 5);
    check(m.Least()[0] == 90, "a request is answered once");
    feed(a, ids[2], 190);
    check(m.Least()[0] == 40, "a round trip is counted from its own request");
    feed(a, ids[4], 320);
    check(m.Least()[0] == 20, "the least of a relay's three");
    check(!m.Complete(), "one relay's answers are not all");
    feed(b, ids[1], 5);
    feed(b, ids[3], 400);
    feed(b, ids[5], 500);
    check(m.Complete() && m.Least()[1] == 5 && !m.Least()[2], "all answered; a relay not pinged has no number");

    if (pass == total) {
        UE_LOGI("relay_ping selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("relay_ping selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::net::relay_ping
