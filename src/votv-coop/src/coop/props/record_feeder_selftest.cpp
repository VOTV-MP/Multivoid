// coop/props/record_feeder_selftest.cpp -- the feeder's pure-model selftest: a fake world of connections, a fake lane and a fake
// bulk sender, driven turn by turn. Dirty marks and newest-wins, stickiness, the first-crossing wait, each class of ending, the
// latch by hash, and the handle keys. No engine call, no session. Run once per session start; each failure logs its own line.

#include "coop/props/record_feeder.h"

#include "ue_wrap/core/log.h"

#include <map>
#include <string>
#include <vector>

namespace coop::props::record_feeder {

namespace B = coop::net::bulk;

namespace {

// The model's world, shared by the lane's function pointers and the feeder's environment.
struct World {
    uint64_t now = 1000;
    std::map<int, uint32_t> conn;             // slot -> connection handle
    bool crossingClear = true;
    size_t cap = 512 * 1024;
    std::map<std::wstring, std::vector<uint8_t>> body;   // key -> what the lane would capture now
    std::map<std::wstring, bool> alive;
    bool captureOk = true;
    bool smallOk = true;
    size_t ceiling = 100;
    struct Stream { int slot; std::vector<uint8_t> body; uint32_t handle; };
    std::vector<Stream> streams;
    std::vector<std::vector<uint8_t>> smalls;
    int sentBulk = 0, sentSmall = 0;
    uint32_t nextHandle = 1;
};
World g_w;

bool Capture(const FeedKey& k, std::vector<uint8_t>& body, SendHead& head) {
    if (!g_w.captureOk) return false;
    const auto it = g_w.body.find(k.key);
    if (it == g_w.body.end()) return false;
    body = it->second;
    head.hash = body.size();
    return true;
}
bool SendSmall(int, const FeedKey&, const std::vector<uint8_t>& body, const SendHead&) {
    if (!g_w.smallOk) return false;
    g_w.smalls.push_back(body);
    return true;
}
void Sent(int, const FeedKey&, const std::vector<uint8_t>&, const SendHead&, bool bulk) { ++(bulk ? g_w.sentBulk : g_w.sentSmall); }
bool Alive(const FeedKey& k) {
    const auto it = g_w.alive.find(k.key);
    return it == g_w.alive.end() || it->second;
}
size_t Ceiling() { return g_w.ceiling; }

std::vector<uint8_t> Bytes(size_t n, uint8_t fill) { return std::vector<uint8_t>(n, fill); }

FeedKey K(const wchar_t* s) {
    FeedKey k;
    k.lane = static_cast<uint8_t>(Lane::Record);
    k.key = s;
    return k;
}

void Setup(Feeder& f) {
    g_w = World{};
    g_w.conn[1] = 77;
    g_w.conn[2] = 88;
    Env env;
    env.nowMs = [] { return g_w.now; };
    env.connectionOf = [](int slot) { const auto it = g_w.conn.find(slot); return it == g_w.conn.end() ? uint32_t{0} : it->second; };
    env.crossingClear = [](int) { return g_w.crossingClear; };
    env.bulkCap = [](int) { return g_w.cap; };
    env.quiet = true;
    env.bulkSend = [](int slot, Lane, const std::vector<uint8_t>& body, EndFn) {
        g_w.streams.push_back({slot, body, g_w.nextHandle});
        return g_w.nextHandle++;
    };
    f.SetEnv(env);
    LaneOps ops;
    ops.capture = &Capture;
    ops.sendSmall = &SendSmall;
    ops.sent = &Sent;
    ops.alive = &Alive;
    ops.smallCeiling = &Ceiling;
    f.SetLane(Lane::Record, ops);
}

}  // namespace

static bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("record_feeder selftest FAIL: %s", what);
    };
    const FeedKey a = K(L"a"), b = K(L"b");

    // The classes of an ending: each reason of the bulk layer lands in exactly one.
    using S = B::SendState;
    using R = B::Reason;
    check(Classify(S::Done, R::Applied) == EndClass::Done, "Done is done");
    for (const R r : {R::Busy, R::PreWorld, R::Abort})
        check(Classify(S::Refused, r) == EndClass::Transient, "Busy, PreWorld and Abort are transient");
    for (const R r : {R::UnknownType, R::Direction, R::Bound, R::Crc, R::Inflate, R::SinkRefused, R::Malformed})
        check(Classify(S::Refused, r) == EndClass::Deterministic, "the refusals the same bytes would meet again are deterministic");
    check(Classify(S::Cancelled, R::Leaving) == EndClass::PeerGone && Classify(S::Cancelled, R::World) == EndClass::PeerGone,
          "Leaving and World clear the peer");

    // Dirty marks, stickiness and newest-wins.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(50, 1);
        check(!f.Take(a, 1, 50, true), "a key under the ceiling and not held goes small");
        check(f.Take(a, 1, 500, true) && f.Held(a, 1), "a key over the ceiling is taken and held");
        check(f.Take(a, 1, 50, true), "a held key stays on the feeder even when its body is small (stickiness)");
        check(!f.Take(a, 2, 50, true) && !f.Held(a, 2), "another slot's feeder is its own");
        check(f.DirtyCount(1, Lane::Record) == 1, "re-marks keep one entry per key");
        g_w.body[L"a"] = Bytes(300, 2);
        g_w.body[L"b"] = Bytes(400, 3);
        f.Take(b, 1, 400, true);
        f.Take(a, 1, 300, true);   // a again: keeps its first place
        f.Tick();
        check(g_w.streams.size() == 1 && g_w.streams[0].body.size() == 300 && g_w.streams[0].body[0] == 2,
              "the first-marked key is served first, from the capture of that moment");
        f.Tick();
        check(g_w.streams.size() == 1, "one stream outstanding: nothing else starts");
        check(f.Take(a, 1, 300, true) && f.DirtyCount(1, Lane::Record) == 2, "the streaming key is held: a newer publish marks it again");
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Done, R::Applied);
        f.Tick();
        check(g_w.streams.size() == 2 && g_w.streams[1].body.size() == 400, "after its end the next key in order is served");
        f.NoteEnd(77, Lane::Record, g_w.streams[1].handle, S::Done, R::Applied);
        f.Tick();
        check(g_w.streams.size() == 3 && g_w.streams[2].body.size() == 300, "the newer publish of the first key follows, newest content");
    }

    // The first crossing waits for the backlog; a key that already streamed does not.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        g_w.crossingClear = false;
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.empty(), "the first crossing waits while the peer's backlog holds an older publish");
        g_w.crossingClear = true;
        f.Tick();
        check(g_w.streams.size() == 1, "and goes once the backlog is empty");
        g_w.crossingClear = false;
        f.Take(a, 1, 300, true);
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Done, R::Applied);
        f.Tick();
        check(g_w.streams.size() == 2, "a key marked while it streamed has crossed already and does not wait again");
    }

    // A transient ending keeps the key dirty on a backoff; the bound ends in a said give-up.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        f.Take(a, 1, 300, true);
        f.Tick();
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Refused, R::Busy);
        f.Tick();
        check(g_w.streams.size() == 1 && f.DirtyCount(1, Lane::Record) == 1, "a Busy ending keeps the key dirty and waits its backoff");
        g_w.now += Feeder::kBackoffMs;
        f.Tick();
        check(g_w.streams.size() == 2, "and feeds it again when the backoff is over");
        g_w.captureOk = false;
        f.NoteEnd(77, Lane::Record, g_w.streams[1].handle, S::Cancelled, R::Abort);
        for (int i = 0; i < Feeder::kMaxTries + 2; ++i) { g_w.now += 100000; f.Tick(); }
        check(f.DirtyCount(1, Lane::Record) == 0, "a key that cannot be captured is dropped after its tries");
    }

    // A deterministic refusal drops the key and latches its content by hash.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        f.Take(a, 1, 300, true);
        f.Tick();
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Refused, R::SinkRefused);
        f.Tick();
        check(f.Latched(1, a) && f.DirtyCount(1, Lane::Record) == 0, "a refusal drops the key and latches its content");
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.size() == 1 && f.DirtyCount(1, Lane::Record) == 0, "the same content published again is not fed");
        g_w.body[L"a"] = Bytes(300, 9);
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.size() == 2 && !f.Latched(1, a), "a changed content is fed, and lifts the latch");
        g_w.body[L"b"] = Bytes(600000, 1);
        f.NoteEnd(77, Lane::Record, g_w.streams[1].handle, S::Done, R::Applied);
        f.Take(b, 1, 600000, true);
        f.Tick();
        check(g_w.streams.size() == 2 && f.Latched(1, b), "a body over the stream's bound is refused and latched, never sent");
    }

    // The peer leaving or its world changing clears its feeder; entries are keyed by the connection handle.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        f.Take(a, 1, 300, true);
        f.Tick();
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Cancelled, R::World);
        f.Tick();
        check(f.Feeders() == 0, "a World ending clears the peer's whole feeder");
        f.Take(a, 1, 300, true);
        f.Tick();
        g_w.conn[1] = 99;   // the slot's next occupant
        f.Tick();
        check(f.Feeders() == 0 && !f.Held(a, 1), "a recycled slot's new connection starts with an empty feeder");
        f.NoteEnd(77, Lane::Record, g_w.streams[1].handle, S::Refused, R::Busy);   // a late callback of the old connection
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.size() == 3 && f.Streaming(1, Lane::Record), "a late callback of the old connection touches nothing of the new one");
        f.NoteEnd(99, Lane::Record, 424242, S::Done, R::Applied);   // another stream's handle on the right connection
        f.Tick();
        check(f.Streaming(1, Lane::Record), "a stale handle on the right connection is ignored");
        f.OnPeerGone(1);
        check(f.Feeders() == 0, "the lanes' peer-gone hook clears the slot's feeders");
    }

    // A key whose prop is gone leaves; a key under the ceiling at its turn goes small; kept bytes go as kept.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        g_w.alive[L"a"] = false;
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.empty() && f.DirtyCount(1, Lane::Record) == 0, "a destroyed key's entry goes");
        g_w.alive[L"a"] = true;
        g_w.body[L"a"] = Bytes(40, 1);
        f.Take(a, 1, 300, true);
        f.Tick();
        check(g_w.streams.empty() && g_w.smalls.size() == 1 && g_w.sentSmall == 1, "a key that shrank under the ceiling is sent small at its turn");
        Kept k;
        k.body = std::make_shared<const std::vector<uint8_t>>(Bytes(250, 7));
        f.Take(b, 1, 250, false, &k);
        g_w.body[L"b"] = Bytes(260, 8);
        f.Tick();
        check(g_w.streams.size() == 1 && g_w.streams[0].body[0] == 7, "kept bytes are sent as they were kept");
        g_w.body[L"b"] = Bytes(260, 8);
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Done, R::Applied);
        f.Take(b, 1, 260, false, &k);
        f.Take(b, 1, 260, false);   // a later publish rebuilt from live state supersedes them
        f.Tick();
        check(g_w.streams.size() == 2 && g_w.streams[1].body[0] == 8, "a later capture of the key supersedes the kept bytes");
        g_w.smallOk = false;
        g_w.body[L"a"] = Bytes(40, 1);
        f.NoteEnd(77, Lane::Record, g_w.streams[1].handle, S::Done, R::Applied);
        f.Take(a, 1, 300, true);
        f.Tick();
        check(f.DirtyCount(1, Lane::Record) == 1, "a refused small send leaves the key dirty on its backoff");
    }

    // Relayed bodies are bounded in bytes per peer: past the bound the oldest kept key is dropped.
    {
        Feeder f;
        Setup(f);
        Kept k;
        k.body = std::make_shared<const std::vector<uint8_t>>(Bytes(400 * 1024, 5));
        const FeedKey c = K(L"c"), d = K(L"d"), e = K(L"e");
        f.Take(c, 1, k.body->size(), false, &k);
        f.Take(d, 1, k.body->size(), false, &k);
        f.Take(e, 1, k.body->size(), false, &k);
        check(f.DirtyCount(1, Lane::Record) == 2 && !f.Held(c, 1) && f.Held(d, 1) && f.Held(e, 1),
              "the relayed bodies a peer holds are bounded in bytes, the oldest key dropped first");
    }

    // A key that streams while the dirty set is full is held, never sent small behind its own stream; if no place frees it is dropped.
    {
        Feeder f;
        Setup(f);
        g_w.body[L"a"] = Bytes(300, 1);
        f.Take(a, 1, 300, true);
        f.Tick();
        check(f.Streaming(1, Lane::Record), "the key streams");
        for (size_t i = 0; i < Feeder::kMaxDirtyPerPeer; ++i) {
            FeedKey fill = K(L"k");
            fill.key += std::to_wstring(i);
            f.Take(fill, 1, 300, true);
        }
        check(f.Take(a, 1, 300, true) && f.DirtyCount(1, Lane::Record) == Feeder::kMaxDirtyPerPeer,
              "a streaming key's newer publish is taken when the dirty set is full, and does not go small");
        f.NoteEnd(77, Lane::Record, g_w.streams[0].handle, S::Done, R::Applied);
        f.Tick();
        check(!f.Held(a, 1), "a held key with no place free once its stream is over is dropped");
    }

    UE_LOGI("record_feeder selftest: %d/%d", pass, total);
    return pass == total;
}

// Once per process: the props subsystems call it from their install block, which runs again every tick.
bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::props::record_feeder
