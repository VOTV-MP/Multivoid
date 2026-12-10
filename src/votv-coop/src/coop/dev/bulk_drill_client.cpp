// coop/dev/bulk_drill_client.cpp -- the bulk drill's follower: the client says hello, runs the phase the host's go names, and
// says done when its own end event has come. See coop/dev/bulk_drill.h.

#include "bulk_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/net/session.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "ue_wrap/core/log.h"

#include <cstdio>
#include <cstring>

namespace coop::dev::bulk_drill_detail {
namespace {

// The phase numbers are the host's (bulk_drill_host.cpp): the client reads the go token and runs the phase it names. The
// phases the host acts in have no client work except the two that watch for an event.
enum Phase : uint8_t {
    kPSizesH, kPSizesC, kPRefused, kPDirection, kPSecond, kPCancel, kPStale, kPCorrupt, kPHostMal, kPPriority, kPDisc,
    kPMib, kPCmal
};

bool     g_helloQueued = false;
bool     g_lifeDone = false;
int      g_phase = -1;     // the phase the client is running; -1 between phases
int      g_sub = 0;
uint64_t g_stepMs = 0;
uint32_t g_baseStayed = 0, g_baseLeft = 0;
char     g_last[160] = {};

constexpr uint8_t kClientSizes[] = {kS1B, kS56K, kS56K1, kS1MZ, kS1MX};
constexpr int     kClientSizeCount = static_cast<int>(sizeof(kClientSizes));

int ClientLife() { return coop::config::ReadEnv("VOTVCOOP_BULK_DRILL_LIFE") == "2" ? 2 : 1; }

void Wait(const char* what) {
    if (std::strcmp(g_last, what) == 0) return;
    std::snprintf(g_last, sizeof(g_last), "%s", what);
    Note("waiting for %s", what);
}

void BeginPhase(int p) {
    g_phase = p;
    g_sub = 0;
    g_stepMs = NowMs();
    ResetSent();
    g_baseStayed = B::Events().hostStayed.load(std::memory_order_acquire);
    g_baseLeft = B::Events().hostLeft.load(std::memory_order_acquire);
    Note("phase %d begins", p);
}

// The phase is over on this side: its done goes to the host, which judges what landed there.
Prog Finish() {
    QueueToken(kTokDone | static_cast<uint32_t>(g_phase));
    g_phase = -1;
    g_stepMs = NowMs();
    return Prog::Ok;
}

// A stream held at 50% and then cancelled by its own sender: the held status is the event that says the stream is
// mid-flight, and the cancel's end is the handle's.
Prog HoldThenCancel(int leg, bool chunkAfter) {
    B::SendOptions hold;
    hold.holdAtPct = 50;
    hold.chunkAfterCancel = chunkAfter;
    switch (g_sub) {
    case 0:
        if (!Start(0, leg, hold)) return Prog::Over;
        g_sub = 1;
        return Prog::Running;
    case 1:
        if (!B::Status(Of(leg).h).held) {
            Wait("the stream's hold at 50%");
            return Prog::Running;
        }
        if (!B::Cancel(Of(leg).h)) {
            Fail("the held stream could not be cancelled");
            return Prog::Over;
        }
        g_sub = 2;
        return Prog::Running;
    default: return Judge(leg, Want::Cancelled, B::Reason::Abort);
    }
}

// A second Begin of DevHigh while the first is open: it is refused busy, the first lands.
Prog Second() {
    B::SendOptions second;
    second.secondOutstanding = true;
    switch (g_sub) {
    case 0:
        if (!Start(0, kSecA)) return Prog::Over;
        g_sub = 1;
        return Prog::Running;
    case 1:
        if (B::Status(Of(kSecA).h).state != B::SendState::Sending) {
            const Prog p = Judge(kSecA, Want::Done);
            if (p == Prog::Over) return p;
            if (p == Prog::Ok) {
                Fail("the first stream was done before its second Begin could be sent");
                return Prog::Over;
            }
            Wait("the first stream to be sending");
            return Prog::Running;
        }
        if (!Start(0, kSecB, second)) return Prog::Over;
        g_sub = 2;
        return Prog::Running;
    default: {
        const Prog b = Judge(kSecB, Want::Refused, B::Reason::Busy);
        const Prog a = Judge(kSecA, Want::Done);
        if (a == Prog::Over || b == Prog::Over) return Prog::Over;
        return a == Prog::Ok && b == Prog::Ok ? Prog::Ok : Prog::Running;
    }
    }
}

// An honest cancel, then the next stream of the type: it lands.
Prog CancelThenNext() {
    if (g_sub < 3) {
        const Prog p = HoldThenCancel(kCancel, false);
        if (p != Prog::Ok) return p;
        g_sub = 3;
        if (!Start(0, kAfter)) return Prog::Over;
        return Prog::Running;
    }
    return Judge(kAfter, Want::Done);
}

// The host's skipped id: the client stays, and its own counter of that line is the event. Under the red the client leaves
// instead, and that leave is the FAIL.
Prog WatchHostMalformed() {
    B::DevEvents& ev = B::Events();
    if (ev.hostLeft.load(std::memory_order_acquire) > g_baseLeft) {
        Fail("the client left the host over the host's malformed stream; it must stay");
        return Prog::Over;
    }
    if (ev.hostStayed.load(std::memory_order_acquire) > g_baseStayed) {
        Note("the host's malformed stream was ended and the client stayed");
        return Prog::Ok;
    }
    Wait("this client's line that it stayed through the host's malformed stream");
    return Prog::Running;
}

// A skipped id, then one more stream behind it: the host ends this client for the first, and the second must never land.
Prog ClientMalformed() {
    B::SendOptions skip;
    skip.skipIdOnce = true;
    if (!Start(0, kCmalA, skip) || !Start(0, kCmalB)) return Prog::Over;
    g_phase = -1;  // the host's verdict ends the drill
    return Prog::Ok;
}

Prog RunPhase() {
    switch (g_phase) {
    case kPSizesC: return RunSequence(0, kClientSizes, kClientSizeCount, g_sub);
    case kPRefused: {
        B::SendOptions over;
        over.skipLocalBound = true;
        if (g_sub == 0) {
            if (!Start(0, kRefused, over)) return Prog::Over;
            g_sub = 1;
            return Prog::Running;
        }
        return Judge(kRefused, Want::Refused, B::Reason::Bound);
    }
    case kPDirection: {
        B::SendOptions wrongWay;
        wrongWay.skipLocalDirection = true;
        if (g_sub == 0) {
            if (!Start(0, kDirection, wrongWay)) return Prog::Over;
            g_sub = 1;
            return Prog::Running;
        }
        return Judge(kDirection, Want::Refused, B::Reason::Direction);
    }
    case kPSecond: return Second();
    case kPCancel: return CancelThenNext();
    case kPStale: return HoldThenCancel(kStale, true);
    case kPCorrupt: {
        B::SendOptions bent;
        bent.corruptAfterCrc = true;
        if (g_sub == 0) {
            if (!Start(0, kCorrupt, bent)) return Prog::Over;
            g_sub = 1;
            return Prog::Running;
        }
        return Judge(kCorrupt, Want::Refused, B::Reason::Crc);
    }
    case kPHostMal: return WatchHostMalformed();
    case kPCmal: return ClientMalformed();
    default:  // a phase the host acts in alone: nothing to do here, and no done to say
        g_phase = -1;
        return Prog::Running;
    }
}

}  // namespace

void ClientReset() {
    // The red's leave ends the session before a later tick can read it: the teardown is the last place to judge the leg.
    if (g_phase == kPHostMal && B::Events().hostLeft.load(std::memory_order_acquire) > g_baseLeft)
        Fail("the client left the host over the host's malformed stream; it must stay");
    g_helloQueued = false;
    g_lifeDone = false;
    g_phase = -1;
    g_sub = 0;
}

void ClientTick(coop::net::Session& s) {
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    PumpToken(s, 0);
    if (!g_helloQueued) {
        g_helloQueued = true;
        g_stepMs = NowMs();
        QueueToken(kTokHello | static_cast<uint32_t>(ClientLife()));
        Note("hello, life %d", ClientLife());
        return;
    }
    if (g_lifeDone) return;
    uint32_t tok = 0;
    if (TakeToken(tok)) {
        const uint32_t kind = tok & 0xF000;
        if (kind == kTokGo) {
            BeginPhase(static_cast<int>(tok & 0xFFF));
        } else if (kind == kTokLifeEnd) {
            g_lifeDone = true;
            g_phase = -1;
            UE_LOGI("%s", kLifeDoneLine);
            return;
        }
    }
    if (g_phase < 0) {
        if (NowMs() - g_stepMs > kBoundMs) Invalid("the host's next go never came");
        return;
    }
    const Prog p = RunPhase();
    if (p == Prog::Running) {
        if (NowMs() - g_stepMs > kBoundMs) Invalid("phase %d: %s never came", g_phase, g_last);
        return;
    }
    if (p == Prog::Ok && g_phase >= 0) Finish();
}

}  // namespace coop::dev::bulk_drill_detail
