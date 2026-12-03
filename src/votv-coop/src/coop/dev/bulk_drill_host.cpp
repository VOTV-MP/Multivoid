// coop/dev/bulk_drill_host.cpp -- the bulk drill's conductor: the host walks the phases in order, sends each one's go to the
// client, acts in its own phases and judges the ones the client acts in. See coop/dev/bulk_drill.h.

#include "bulk_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/end_reason.h"
#include "coop/net/session.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace coop::dev::bulk_drill_detail {
namespace {

// The phases, in order. The client acts in the ones named C, the host in the ones named H; life 2 starts at kPMib.
enum Phase : uint8_t {
    kPSizesH, kPSizesC, kPRefused, kPDirection, kPSecond, kPCancel, kPStale, kPCorrupt, kPHostMal, kPPriority, kPDisc,
    kPMib, kPCmal, kPhaseCount
};

const char* PhaseName(int p) {
    static const char* const names[kPhaseCount] = {
        "sizes host-to-client", "sizes client-to-host", "refused", "direction", "second-begin", "cancel", "stale-chunk",
        "corrupt", "host-malformed", "priority", "disconnect", "life-2 stream", "client-malformed"};
    return p >= 0 && p < kPhaseCount ? names[p] : "?";
}

enum class State : uint8_t { WaitHello, WaitSlot, Running };

State    g_state = State::WaitHello;
int      g_life = 1;       // the life of the client the host is serving
int      g_slot = 0;       // that client's slot
int      g_phase = 0;
int      g_sub = 0;        // a step inside the phase
bool     g_gotDone = false;  // the client's done for this phase has arrived
bool     g_goPending = false;  // the phase's go has not reached the session yet: the host acts after it
uint64_t g_stepMs = 0;     // the last time the phase moved: a wait that outlasts kBoundMs is INVALID
char     g_last[160] = {};

// The counters the phase's event is read against, taken when the phase begins.
uint32_t g_baseSwitch = 0, g_baseClosed = 0, g_baseEnded = 0;

constexpr uint8_t kHostSizes[] = {kS1B, kS56K, kS56K1, kS1MZ, kS1MX, kS24M};
constexpr int     kHostSizeCount = static_cast<int>(sizeof(kHostSizes));
constexpr uint8_t kLife2Legs[] = {kL2Mib};

void Wait(const char* what) {
    if (std::strcmp(g_last, what) == 0) return;
    std::snprintf(g_last, sizeof(g_last), "%s", what);
    Note("waiting for %s", what);
}

void BeginPhase(int p) {
    g_phase = p;
    g_sub = 0;
    g_gotDone = false;
    g_stepMs = NowMs();
    ResetSent();
    g_baseSwitch = B::Events().classSwitches.load(std::memory_order_acquire);
    g_baseClosed = B::Events().connClosed.load(std::memory_order_acquire);
    g_baseEnded = B::Events().clientEnded.load(std::memory_order_acquire);
    QueueToken(kTokGo | static_cast<uint32_t>(p));
    g_goPending = true;
    Note("phase %s begins", PhaseName(p));
}

// The client acts: the phase ends on its done, and what landed here is read then (a landing a leg forbids was already a
// FAIL at its Apply).
Prog WaitClient(std::initializer_list<int> mustLand, std::initializer_list<int> mustNot) {
    if (!g_gotDone) {
        Wait("the client's done for this phase");
        return Prog::Running;
    }
    for (const int leg : mustLand)
        if (Applies(leg) != 1) {
            Fail("leg %s was applied %u times on the host; once was expected", SpecOf(leg).name, Applies(leg));
            return Prog::Over;
        }
    for (const int leg : mustNot)
        if (Applies(leg) != 0) {
            Fail("leg %s was applied on the host and must not have been", SpecOf(leg).name);
            return Prog::Over;
        }
    return Prog::Ok;
}

// The host's skipped id: the client stays and says so (its done), the host's stream is refused malformed, and a 1 B stream
// then lands on that client.
Prog HostMalformed() {
    B::SendOptions skip;
    skip.skipIdOnce = true;
    switch (g_sub) {
    case 0:
        if (!Start(g_slot, kHostSkip, skip)) return Prog::Over;
        g_sub = 1;
        return Prog::Running;
    case 1: {
        const Prog p = Judge(kHostSkip, Want::Refused, B::Reason::Malformed);
        if (p != Prog::Ok) return p;
        if (!g_gotDone) {
            Wait("the client's line that it stayed");
            return Prog::Running;
        }
        if (!Start(g_slot, kHostAfter)) return Prog::Over;
        g_sub = 2;
        return Prog::Running;
    }
    default: return Judge(kHostAfter, Want::Done);
    }
}

// A low class stream, and a high one begun in its middle: the sender's class switch is the event, and it must come before
// the low stream's last chunk is handed over.
Prog Priority() {
    switch (g_sub) {
    case 0:
        if (!Start(g_slot, kPrioLow)) return Prog::Over;
        g_sub = 1;
        return Prog::Running;
    case 1:
        if (B::Status(Of(kPrioLow).h).state != B::SendState::Sending) {
            const Prog p = Judge(kPrioLow, Want::Done);
            if (p != Prog::Ok) return p;
            Fail("the low class stream was done before it was seen sending");
            return Prog::Over;
        }
        if (!Start(g_slot, kPrioHigh)) return Prog::Over;
        g_sub = 2;
        return Prog::Running;
    case 2: {
        B::DevEvents& ev = B::Events();
        if (ev.classSwitches.load(std::memory_order_acquire) > g_baseSwitch) {
            if (ev.lastSwitchFrom.load() != 2 || ev.lastSwitchTo.load() != 1) {
                Fail("the sender switched class %d -> %d; 2 -> 1 was expected", ev.lastSwitchFrom.load(),
                     ev.lastSwitchTo.load());
                return Prog::Over;
            }
            Note("the high class went ahead of the low one: class switch 2 -> 1");
            g_sub = 3;
            return Prog::Running;
        }
        const B::SendState low = B::Status(Of(kPrioLow).h).state;
        if (Of(kPrioLow).ended || low == B::SendState::Sent) {
            Fail("the low class stream's last chunk went out before the high class stream began: no class switch");
            return Prog::Over;
        }
        Wait("the sender's class switch 2 -> 1");
        return Prog::Running;
    }
    default: {
        const Prog a = Judge(kPrioLow, Want::Done);
        const Prog b = Judge(kPrioHigh, Want::Done);
        if (a == Prog::Over || b == Prog::Over) return Prog::Over;
        return a == Prog::Ok && b == Prog::Ok ? Prog::Ok : Prog::Running;
    }
    }
}

// A stream held at 50%; the client is told life 1 is over, the rig kills it, and the sender's closed line must count the
// held stream.
Prog Disconnect() {
    B::SendOptions hold;
    hold.holdAtPct = 50;
    switch (g_sub) {
    case 0:
        if (!Start(g_slot, kDisc, hold)) return Prog::Over;
        g_sub = 1;
        return Prog::Running;
    case 1:
        if (!B::Status(Of(kDisc).h).held) {
            Wait("the stream's hold at 50%");
            return Prog::Running;
        }
        QueueToken(kTokLifeEnd);
        g_sub = 2;
        return Prog::Running;
    default: {
        B::DevEvents& ev = B::Events();
        if (ev.connClosed.load(std::memory_order_acquire) <= g_baseClosed) {
            Wait("the connection's closed line");
            return Prog::Running;
        }
        const int streams = ev.lastClosedStreams.load();
        if (streams < 1) {
            Fail("the connection closed with %d streams counted; the held stream was one", streams);
            return Prog::Over;
        }
        Note("the connection closed with %d stream(s) ended", streams);
        return Prog::Ok;
    }
    }
}

// The client's skipped id ends that client; its next stream must not land.
Prog ClientMalformed() {
    if (B::Events().clientEnded.load(std::memory_order_acquire) > g_baseEnded) {
        const uint8_t why = B::Events().lastClientEnd.load(std::memory_order_acquire);
        if (why != static_cast<uint8_t>(coop::net::EndReason::MalformedTransfer)) {
            Fail("the host ended the client for end reason %u; its skipped id (MV-H37) was expected",
                 static_cast<unsigned>(why));
            return Prog::Over;
        }
        if (Applies(kCmalA) + Applies(kCmalB) != 0) {
            Fail("a stream of the ended client landed on the host");
            return Prog::Over;
        }
        Pass("every rule held: the host ended the client for its skipped id (MV-H37) and its next stream never landed");
        return Prog::Over;  // the verdict is said; Over only stops the phase machine
    }
    Wait("the host's line that it ended the client (MV-H37)");
    return Prog::Running;
}

Prog RunPhase() {
    switch (g_phase) {
    case kPSizesH: return RunSequence(g_slot, kHostSizes, kHostSizeCount, g_sub);
    case kPSizesC: return WaitClient({kS1B, kS56K, kS56K1, kS1MZ, kS1MX}, {});
    case kPRefused: return WaitClient({}, {kRefused});
    case kPDirection: return WaitClient({}, {kDirection});
    case kPSecond: return WaitClient({kSecA}, {kSecB});
    case kPCancel: return WaitClient({kAfter}, {kCancel});
    case kPStale: {
        // The stale chunk is the host's own event: its line names the stream the client cancelled.
        const uint32_t id = AdmittedId(kStale);
        if (id != 0 && B::Events().staleChunks.load(std::memory_order_acquire) > 0 &&
            B::Events().lastStaleId.load(std::memory_order_acquire) == id) {
            Note("a stale chunk of the cancelled stream %u was dropped, unanswered", id);
            return Prog::Ok;
        }
        Wait("the host's stale-chunk line for the cancelled stream");
        return Prog::Running;
    }
    case kPCorrupt: return WaitClient({}, {kCorrupt});
    case kPHostMal: return HostMalformed();
    case kPPriority: return Priority();
    case kPDisc: return Disconnect();
    case kPMib: return RunSequence(g_slot, kLife2Legs, 1, g_sub);
    case kPCmal: return ClientMalformed();
    default: return Prog::Over;
    }
}

}  // namespace

void HostLinkClosed() {
    // A client leaving is a leg of the disconnect and client-malformed phases; anywhere else the rig sees the client's own
    // end, so the host only says it.
    if (g_state == State::Running) Note("the client's link closed during phase %s", PhaseName(g_phase));
}

void HostTick(coop::net::Session& s) {
    if (g_slot > 0) PumpToken(s, g_slot);
    uint32_t tok = 0;
    switch (g_state) {
    case State::WaitHello:
        if (TakeToken(tok) && (tok & 0xF000) == kTokHello) {
            if (static_cast<int>(tok & 0xFFF) != g_life) {
                Invalid("a client of life %u said hello; life %d was expected", tok & 0xFFFu, g_life);
                return;
            }
            Note("the client's hello, life %d", g_life);
            g_state = State::WaitSlot;
            g_stepMs = NowMs();
        } else {
            Wait("the client's hello");
            if (!s.connected()) g_stepMs = 0;  // the bound counts from a client's connect, not from an empty host
            else if (g_stepMs == 0) g_stepMs = NowMs();
            else if (NowMs() - g_stepMs > kBoundMs) Invalid("the client's hello never came");
        }
        return;
    case State::WaitSlot:
        for (int i = 1; i < coop::net::kMaxPeers && g_slot == 0; ++i)
            if (s.IsSlotWorldReady(i)) g_slot = i;
        if (g_slot == 0) {
            Wait("a client slot that is world-ready");
            if (NowMs() - g_stepMs > kBoundMs) Invalid("no client slot became world-ready");
            return;
        }
        g_state = State::Running;
        BeginPhase(g_life == 1 ? kPSizesH : kPMib);
        return;
    case State::Running:
        break;
    }
    if (TakeToken(tok) && (tok & 0xF000) == kTokDone) {
        if (static_cast<int>(tok & 0xFFF) == g_phase) {
            g_gotDone = true;
            g_stepMs = NowMs();
        }
    }
    if (g_goPending) {  // the phase's go reaches the client before the host acts
        if (TokenPending()) return;
        g_goPending = false;
    }
    const Prog p = RunPhase();
    if (p == Prog::Running) {
        if (NowMs() - g_stepMs > kBoundMs) Invalid("phase %s: %s never came", PhaseName(g_phase), g_last);
        return;
    }
    if (p == Prog::Over) return;  // the FAIL, INVALID or PASS is said
    g_stepMs = NowMs();
    if (g_phase == kPDisc) {
        // Life 1 is over with the client's connection; the next hello is the rejoined client's.
        g_state = State::WaitHello;
        g_life = 2;
        g_slot = 0;
        g_stepMs = 0;
        return;
    }
    BeginPhase(g_phase + 1);
}

}  // namespace coop::dev::bulk_drill_detail
