// coop/dev/erie_drill_many.cpp -- the Erie drill's many arm: what fifty living Eries cost, on each side. See
// coop/dev/erie_drill.h.
//
// The host lays fifty holds in a grid ahead of its player. From the fiftieth mirror the client has bound, both peers say one
// MEASURE line a second for thirty seconds: the frame time, the creature pose bytes a second and the copies bound. There is
// no bar to pass: the lines are the result.

#include "erie_drill_detail.h"

#include "coop/net/npc_pose_bytes.h"
#include "coop/net/session.h"

#include <windows.h>

#include <algorithm>
#include <chrono>

namespace coop::dev::erie_drill::detail {

namespace PB = coop::net::npc_pose_bytes;

namespace {

constexpr int kMany = 50, kRow = 10;
constexpr float kApartCm = 120.f;
constexpr int kSeconds = 30;

// One side's frames and pose bytes over the seconds it has measured.
struct Meter {
    using Clock = std::chrono::steady_clock;
    Clock::time_point at{}, frameAt{};
    uint64_t bytes = 0;
    int frames = 0, said = 0;
    double worstMs = 0.0;

    static uint64_t Bytes(bool host) { return host ? PB::Built() : PB::Taken(); }

    void Start(bool host) {
        at = frameAt = Clock::now();
        bytes = Bytes(host);
    }

    // True once the last second's line is said.
    bool Tick(bool host, int bound) {
        const Clock::time_point now = Clock::now();
        ++frames;
        worstMs = (std::max)(worstMs, std::chrono::duration<double, std::milli>(now - frameAt).count());
        frameAt = now;
        const double ms = std::chrono::duration<double, std::milli>(now - at).count();
        if (ms < 1000.0) return false;
        const uint64_t total = Bytes(host);
        Fact("MEASURE many %s: frame %.1f ms (max %.1f), creature pose %llu B/s, copies bound %d", host ? "host" : "client",
             ms / frames, worstMs, static_cast<unsigned long long>((total - bytes) * 1000 / static_cast<uint64_t>(ms)), bound);
        at = now;
        bytes = total;
        frames = 0;
        worstMs = 0.0;
        return ++said >= kSeconds;
    }
};
Meter g_meter;

enum class St { Start, WaitAll, Measure, WaitHost, Done };
St g_h = St::Start, g_c = St::Start;
Wait g_hostWait, g_clientWait;
uint64_t g_countedAt = 0;
int g_bound = 0;
int g_fewest = kMany;   // the client: the fewest bound at any time of its thirty seconds

// The living Eries an element names here, counted twice a second.
int Bound() {
    const uint64_t now = ::GetTickCount64();
    if (now - g_countedAt >= 500) {
        g_countedAt = now;
        const Counted n = CountLiving();
        g_bound = n.all - n.unnamed;
    }
    return g_bound;
}

}  // namespace

void ManyHostTick(coop::net::Session& s) {
    switch (g_h) {
    case St::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        for (int i = 0; i < kMany; ++i)
            if (!LayPropAt(L"prop_erieHold_C", kAheadCm + kApartCm * static_cast<float>(i / kRow),
                           kApartCm * (static_cast<float>(i % kRow) - 0.5f * (kRow - 1))))
                return Invalid("an Erie hold did not spawn");
        Fact("laid %d Erie holds", kMany);
        g_h = St::WaitAll;
        g_hostWait.Start();
        return;
    case St::WaitAll:
        if (!Heard(kReady)) {
            if (g_hostWait.Late("the client never said it bound fifty", kBoundMs * 3))
                Fact("the host named %d of %d", Bound(), kMany);
            return;
        }
        g_meter.Start(true);
        g_h = St::Measure;
        g_hostWait.Start();
        return;
    case St::Measure:
        if (!g_meter.Tick(true, Bound())) return;
        Say(s, kActed);
        g_h = St::Done;
        g_hostWait.Start();
        return;
    case St::Done:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void ManyClientTick(coop::net::Session& s) {
    switch (g_c) {
    case St::Start:
        if (!ClientMayStart()) return;
        g_c = St::WaitAll;
        g_clientWait.Start();
        return;
    case St::WaitAll:
        if (Bound() < kMany) {
            if (g_clientWait.Late("fifty of the host's Eries never stood here as mirrors", kBoundMs * 2))
                Fact("only %d of %d were bound", Bound(), kMany);
            return;
        }
        Say(s, kReady);
        g_meter.Start(false);
        g_c = St::Measure;
        return;
    case St::Measure:
        g_fewest = (std::min)(g_fewest, Bound());
        if (!g_meter.Tick(false, Bound())) return;
        g_c = St::WaitHost;
        g_clientWait.Start();
        return;
    case St::WaitHost:
        if (!Heard(kActed)) {
            g_clientWait.Late("the host never finished its thirty seconds");
            return;
        }
        g_c = St::Done;
        if (g_fewest < kMany) return Invalid("only %d of %d stood bound all the thirty seconds", g_fewest, kMany);
        return Pass("fifty Eries stood bound for thirty seconds: see the MEASURE lines");
    case St::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
