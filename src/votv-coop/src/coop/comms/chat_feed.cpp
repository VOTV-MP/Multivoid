#include "coop/comms/chat_feed.h"

#include "coop/comms/chat_tabs.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"

#include "l10n/sink_log.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <intrin.h>  // _ReturnAddress: the sink log names the code that pushed a line
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace coop::chat_feed {

namespace {

// A live line lives kTtlMs, fading over the last kFadeMs; the fade-in is the arrival ramp,
// short enough to feel instant and long enough to read as motion.
constexpr uint64_t kTtlMs    = 11000;
constexpr uint64_t kFadeMs   = 1500;
constexpr uint64_t kFadeInMs = 220;

struct Entry {
    std::string text;
    uint64_t    key = 0;               // total order + identity (chat_feed.h)
    uint64_t    bornMs = 0;            // wall birth (fade clock base) -- NOT identity
    uint64_t    bornSuspendedMs = 0;   // the suspension accumulator AT BIRTH (see below)
    uint32_t    nickArgb = 0;
    uint8_t     nickBegin = 0;
    uint8_t     nickLen = 0;
    uint32_t    bodyRgb = 0;           // 0 = the ordinary colour
    Keep        keep = Keep::Transient;
    uint16_t    channel = 0;           // a chat line's channel, and its name below
    std::string tag;
};

// Lines queued by PushDelayed, promoted into the live tier by Tick once due. The due time is
// wall clock on purpose: the delay is about when the line should appear, not how long it then
// lives. Game thread only.
struct Pending {
    std::string text;
    uint64_t    dueMs = 0;
    Keep        keep = Keep::Transient;
    uint32_t    bodyRgb = 0;
};
std::deque<Pending> g_pending;

// The reveal state, the one place that answers whether the history is being read. Set by the chat bar and by the chat
// drill, both on the game thread; atomics, and it never touches the line store.
std::atomic<bool>     g_chatOpen{false};
std::atomic<uint64_t> g_closeAtMs{0};
std::atomic<bool>     g_retentionFrozen{false};

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The suspended TTL clock, game thread. While the reveal is up the TTL must not advance, or a
// player reading history watches it expire under them. Stamping the birth forward is not
// available, since the open edge only writes an atomic and never the store; so wall time keeps
// running and the suspended portion is accumulated, then subtracted. The subtraction is the
// trap: a line born during a reveal has a near-zero wall age while the accumulator is large, so
// a global total would underflow an unsigned age straight past the TTL and pop the message. Each entry therefore
// snapshots the accumulator at birth and is aged against the suspension accrued since, which
// is bounded above by the wall time since birth: non-negative by construction. The
// accumulator only advances forward, only on the game thread, at the top of every entry point
// that reads it; a reveal edge landing between two ticks is attributed to the next slice, an
// error bounded by one tick.
uint64_t g_suspendedMs = 0;
uint64_t g_lastAdvanceMs = 0;
bool     g_revealLatched = false;

bool RevealActiveNow() {
    if (g_chatOpen.load(std::memory_order_relaxed)) return true;
    const uint64_t closedAt = g_closeAtMs.load(std::memory_order_relaxed);
    return closedAt != 0 && NowMs() - closedAt < kRevealMs;
}

void AdvanceSuspension(uint64_t now) {
    if (g_lastAdvanceMs == 0) g_lastAdvanceMs = now;
    if (now > g_lastAdvanceMs) {
        if (g_revealLatched) g_suspendedMs += now - g_lastAdvanceMs;
        g_lastAdvanceMs = now;
    }
    // Sampled after accounting the slice that just elapsed, so the latch always describes a slice
    // that is already closed.
    g_revealLatched = RevealActiveNow();
}

uint64_t EffectiveAgeMs(const Entry& e, uint64_t now) {
    const int64_t wall = static_cast<int64_t>(now - e.bornMs);
    const int64_t held = static_cast<int64_t>(g_suspendedMs - e.bornSuspendedMs);
    const int64_t age  = wall - held;
    // The birth snapshot makes held-at-most-wall structural. The clamp is not a fix for a known
    // case: if the invariant were ever broken the line ages normally rather than expiring
    // instantly, the exact failure this mechanism exists to prevent.
    return age > 0 ? static_cast<uint64_t>(age) : 0;
}

// A composed line is up to 285 bytes (the nick cap, the separator and the wire text) against a
// 256-byte line, so it can overflow, and it must be cut on a character boundary: a byte cut
// splits a multi-byte sequence and puts ill-formed UTF-8 on the exact surface the receive
// boundary was hardened to keep it off. Cut once, at birth, so no reader truncates again.
constexpr size_t kMaxTextBytes = 255;
void SetText(Entry& e, const std::string& utf8) {
    e.text = coop::text::CapUtf8Bytes(utf8, kMaxTextBytes);
}

// The total order (chat_feed.h): one key, two producers. A numbered wire row sits at (its host line
// sequence, 0). A row with no number (a nearby line off the wire, a join line, a peer action, this peer's
// own notices) sits at (the newest host line applied so far, a tiebreak), so it lands immediately after the
// last thing actually said and before the next; without that base a connecting notice would
// sort in front of a joiner's entire seeded history, since a local counter starting at 1 is
// below every line sequence.
uint32_t g_wireBase = 0;
uint32_t g_tiebreak = 0;
uint64_t NextKey() {
    return (static_cast<uint64_t>(g_wireBase) << 32) | ++g_tiebreak;
}
uint64_t WireKey(uint32_t lineSeq) { return static_cast<uint64_t>(lineSeq) << 32; }

// The dev injection, the must-fail control for the retained tier: a feature only ever shown
// working passes by construction; with this set, a retire drops instead of retaining, so the
// drill must go red.
bool NoRetain() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_no_retain);
    return v;
}

// The tabs drill's must-fail control: with this set, one cap holds every tab's history, so talk in one takes another's.
bool CapAll() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_cap_all);
    return v;
}

// The span arm's must-fail control: with this set, a peer action's nick is kept as a prefix of its
// length, as the feed held it before a translated sentence could move it, so the drill must go red.
bool SpanAsPrefix() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_span_prefix);
    return v;
}

// The resurrection probe: a long-gone line was seen reappearing for half a second and fading
// out again. Static analysis says the store cannot do it (a per-entry alpha rises only during
// the arrival ramp and is monotone-decreasing after), so the mechanism is either a duplicate
// re-push of the same text or something outside this file. Permanent cheap logging so the next
// sighting's log names the path: every push and every destruction is logged, and a push whose
// text matches a line destroyed within a minute is flagged. The probe keys on the key, not the
// birth stamp: two lines promoted in one tick carry the same birth stamp. A retired line is not noted as
// expired, since it still exists and a legitimate re-push must not read as a resurrection.
// No feed log line carries a line's text: each names the entry's key and its byte count, and the
// record keeps the destroyed entry's key so a RESURRECT line pairs with that entry's retire line.
struct Expired {
    char               text[64] = {};
    uint64_t           atMs = 0;
    unsigned long long key = 0;
};
Expired g_expired[8];
int     g_expiredNext = 0;

void NoteDestroyed(const std::string& text, uint64_t key, uint64_t now) {
    Expired& x = g_expired[g_expiredNext];
    g_expiredNext = (g_expiredNext + 1) % 8;
    std::snprintf(x.text, sizeof(x.text), "%s", text.c_str());
    x.atMs = now;
    x.key = key;
}

void ProbeOnPush(const char* via, const Entry& e, size_t linesNow) {
    UE_LOGI("feed: push via=%s keep=%s nickBegin=%u nickLen=%u lines=%zu key=%llu textBytes=%zu",
            via, e.keep == Keep::History ? "history" : "transient",
            static_cast<unsigned>(e.nickBegin), static_cast<unsigned>(e.nickLen), linesNow,
            static_cast<unsigned long long>(e.key), e.text.size());
    for (const Expired& x : g_expired) {
        if (!x.text[0] || x.atMs == 0) continue;
        if (e.bornMs - x.atMs > 60000) continue;
        if (std::strncmp(x.text, e.text.c_str(), sizeof(x.text) - 1) == 0) {
            UE_LOGW("feed: RESURRECT -- same text re-pushed %.1f s after it was destroyed "
                    "(via=%s) key=%llu textBytes=%zu",
                    static_cast<double>(e.bornMs - x.atMs) / 1000.0, via, x.key, e.text.size());
        }
    }
}

// Two clocks, because the two ramps answer different questions. The fade-out asks how long the
// player has had to read this, so it runs on the suspended clock; that suspension is why a
// reader can page back through history without watching it expire. The fade-in asks whether
// this line just appeared on screen, a fact about the screen and therefore wall time. Running
// it on the suspended clock was the chat flicker: send a message with the reveal up, and the
// line is born while the reveal is still closing, so its effective age is pinned at 0 and the
// fade alpha is 0; it is visible only because the view floors alpha at the reveal, and since
// the fade-in and the reveal are both 220 ms, the reveal reaches 0 in the same frame the age
// clock starts, both terms are zero at once, and the row drops out, then fades back in over an
// entrance it had already played. A line on screen for 220 ms has not just arrived. MTA has
// no arrival ramp and ages purely on wall time; the ramp is kept as a deliberate choice, but
// it runs on MTA's clock.
float ComposeAlpha(uint64_t wallAgeMs, uint64_t effAgeMs) {
    if (effAgeMs >= kTtlMs) return 0.f;
    float a = 1.f;
    if (wallAgeMs < kFadeInMs)  // arrival ramp -- WALL time, see above
        a = static_cast<float>(wallAgeMs) / static_cast<float>(kFadeInMs);
    if (effAgeMs > kTtlMs - kFadeMs) {
        // The minimum, not an assignment: a line cannot be entering and expiring at once, but if
        // the constants ever overlap the dimmer of the two is the honest answer.
        const float out = static_cast<float>(kTtlMs - effAgeMs) / static_cast<float>(kFadeMs);
        if (out < a) a = out;
    }
    return a;
}

// The store, an owning type rather than two bare deques: the invariant that matters, retire
// is the only path out of the live set, is not enforceable by a comment over a container whose
// clear, erase and pop all still compile. Both live exits (overflow and expiry) route through
// the same transition, which is also why the seventh message no longer makes the oldest line
// vanish at full opacity: it is not destroyed any more, so its fade is the natural one.
class Store {
public:
    const std::deque<Entry>& live() const { return live_; }
    const std::deque<Entry>& retained() const { return retained_; }
    uint32_t revision() const { return revision_; }

    void Birth(Entry&& e, const char* via) {
        ProbeOnPush(via, e, live_.size() + 1);
        live_.push_back(std::move(e));
        ++revision_;
        while (live_.size() > static_cast<size_t>(kMaxLines)) Retire(via, NowMs());
    }

    // Seed a row directly into the retained tier, bypassing live: the join seed. The seed arrives
    // oldest-first, so in practice every one of them appends at the back.
    void Seed(Entry&& e) {
        InsertRetained(std::move(e));
        ++revision_;
        CapRetained();
    }

    // Expire everything past its suspended TTL. Ages are monotone across the deque (keys and birth
    // stamps are both assigned in order), so the front is the oldest.
    void RetireExpired(uint64_t now) {
        while (!live_.empty() && EffectiveAgeMs(live_.front(), now) >= kTtlMs)
            Retire("expire", now);
    }

    void Rename(uint16_t from, uint16_t to) {
        for (std::deque<Entry>* tier : {&live_, &retained_})
            for (Entry& e : *tier)
                if (e.channel == from) e.channel = to;
        ++revision_;
    }

    void Trim() { CapRetained(); }

    // The whole key, not its upper half: a line this peer made carries there the number of the wire line it follows.
    bool HoldsWire(uint32_t lineSeq) const {
        const uint64_t key = WireKey(lineSeq);
        for (const std::deque<Entry>* tier : {&live_, &retained_})
            for (const Entry& e : *tier)
                if (e.key == key) return true;
        return false;
    }

    void ClearAll() {
        live_.clear();
        retained_.clear();
        ++revision_;
    }

private:
    // The only path out of the live set: a history line moves to the retained tier; a transient
    // one is destroyed and noted for the resurrection probe.
    void Retire(const char* via, uint64_t now) {
        Entry& f = live_.front();
        const bool keep = (f.keep == Keep::History) && !NoRetain();
        UE_LOGI("feed: retire via=%s %s age=%.1fs key=%llu textBytes=%zu", via,
                keep ? "-> history" : "(destroyed)",
                static_cast<double>(EffectiveAgeMs(f, now)) / 1000.0,
                static_cast<unsigned long long>(f.key), f.text.size());
        if (keep) {
            InsertRetained(std::move(f));
        } else {
            NoteDestroyed(f.text, f.key, now);
        }
        live_.pop_front();
        ++revision_;
        CapRetained();
    }

    // The one insertion discipline for the retained tier: both entrances, the join seed and live
    // retirement, come through here, because a deque built by two different rules is not ordered
    // by either. A sorted insert in the seed and a plain append in the retire cannot disagree
    // while every retained row is a wire row; they disagree the moment a locally authored history
    // row retires after a seed has applied. The joiner announcement is exactly that row: it fires
    // at puppet spawn and races the seed, so with the wire base still 0 it keys below every seeded
    // row, and an append would put it behind all of them, making the documented ascending-by-key
    // order false, which the chat's view relies on: it searches its rows by key.
    void InsertRetained(Entry&& e) {
        const uint64_t k = e.key;
        auto at = retained_.end();
        while (at != retained_.begin() && (at - 1)->key > k) --at;
        retained_.insert(at, std::move(e));
    }

    void CapRetained() {
        // Paging back through history freezes eviction, or the rows being read vanish as new ones
        // arrive. A hard ceiling at twice the cap still wins: an unbounded store is not a scroll
        // feature.
        const bool frozen = g_retentionFrozen.load(std::memory_order_relaxed);
        const size_t cap = static_cast<size_t>(frozen ? kMaxHeldLines : kMaxRetained);
        if (retained_.size() <= cap) return;   // no tab can be over
        // The cap is each tab's own. Walked newest first, so a line past its tab's cap is among that tab's oldest.
        const coop::chat_tabs::Model& tabs = coop::chat_tabs::Now();
        std::array<size_t, coop::chat_channels::kMaxRows> held{};
        for (size_t i = retained_.size(); i-- > 0;) {
            const size_t tab = CapAll() ? 0 : static_cast<size_t>(tabs.IndexFor(retained_[i].channel));
            if (++held[tab] <= cap) continue;
            if (frozen) {
                UE_LOGW("feed: retained ceiling hit while paged back (past %zu in a tab) -- "
                        "evicting its oldest history line", cap);
            }
            NoteDestroyed(retained_[i].text, retained_[i].key, NowMs());
            retained_.erase(retained_.begin() + static_cast<std::ptrdiff_t>(i));
            ++revision_;
        }
    }

    std::deque<Entry> live_;
    std::deque<Entry> retained_;
    uint32_t          revision_ = 0;   // chat_feed.h's Revision
};

Store g_store;
uint32_t g_epoch = 0;   // the resets, game thread

// The tabs took another table: a line goes on under its channel's new id, and each tab's history comes down to its cap now,
// not when the next line arrives (tabs that went into one hold one tab's lines).
void TabsFollowed(const std::vector<coop::chat_tabs::Rename>& renames) {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::TabsFollowed)");
    for (const coop::chat_tabs::Rename& r : renames) g_store.Rename(r.from, r.to);
    g_store.Trim();
}

// As the program loads, so no table is followed without the lines.
[[maybe_unused]] const bool g_keepsTheLines = (coop::chat_tabs::SetLineKeeper(&TabsFollowed), true);

}  // namespace

// UTF-8-encode a wide string: a forward to the text module's encoder, the one owner. A
// hand-rolled copy here had diverged from it (a three-byte sequence for an unpaired surrogate
// where the codec drops it), so ill-formed UTF-8 could reach the chat wire. The name is kept
// because the header exports it and the peer-action feed calls it.
std::string ToUtf8(const std::wstring& w) { return coop::text::ToUtf8(w); }

namespace {

// The body of a local push. Every public variant that carries interface text passes the l10n sink
// log first, with its own caller; PushWireChat (the players' chat) never does.
void PushLine(const std::string& utf8Line, Keep keep, uint32_t bodyRgb) {
    const uint64_t now = NowMs();
    AdvanceSuspension(now);
    // A composed line may hold a translator's text: control bytes are dropped (tab kept), as the wide
    // path's conversion drops them, so a line never breaks the row model the wrap code expects.
    std::string clean;
    clean.reserve(utf8Line.size());
    for (char ch : utf8Line)
        if (static_cast<unsigned char>(ch) >= 0x20 || ch == '\t') clean.push_back(ch);
    Entry e;
    SetText(e, clean);
    e.key = NextKey();
    e.bornMs = now;
    e.bornSuspendedMs = g_suspendedMs;
    e.keep = keep;
    e.bodyRgb = bodyRgb;
    g_store.Birth(std::move(e), "event");
}

}  // namespace

void Push(const std::wstring& line, Keep keep) {
    const std::string utf8 = ToUtf8(line);
    l10n::sink_log::ObserveFeed(utf8.c_str(), _ReturnAddress());
    PushLine(utf8, keep, 0);
}

void Push(const std::string& utf8Line, Keep keep, uint32_t bodyRgb) {
    l10n::sink_log::ObserveFeed(utf8Line.c_str(), _ReturnAddress());
    PushLine(utf8Line, keep, bodyRgb);
}

void PushWireChat(const std::string& utf8Line, uint8_t nickByteLen, uint32_t nickArgb,
                  uint32_t lineSeq, bool seeded, uint16_t channel, const std::string& tag) {
    // An unrecorded line is never part of a join seed, which is read from the record.
    if (lineSeq == 0 && seeded) {
        UE_LOGW("feed: a seeded line with no number -- dropped");
        return;
    }
    const uint64_t now = NowMs();
    AdvanceSuspension(now);
    Entry e;
    SetText(e, utf8Line);
    // A line with no number stands where an action line does: behind the newest numbered one.
    e.key = lineSeq != 0 ? WireKey(lineSeq) : NextKey();
    e.bornMs = now;
    e.bornSuspendedMs = g_suspendedMs;
    e.nickLen  = (nickByteLen <= e.text.size()) ? nickByteLen : 0;
    e.nickArgb = nickArgb;
    e.keep     = Keep::History;
    e.channel  = channel;
    e.tag      = tag;
    // The base advances for both tiers: a seeded row is still the newest thing this peer knows was
    // said, so a local notice pushed after the seed must sort after it.
    if (lineSeq > g_wireBase) g_wireBase = lineSeq;
    if (seeded) {
        g_store.Seed(std::move(e));
    } else {
        g_store.Birth(std::move(e), "chat");
    }
}

void PushAction(const std::string& utf8Line, uint8_t nickBegin, uint8_t nickByteLen, uint32_t nickArgb, uint32_t bodyRgb) {
    l10n::sink_log::ObserveFeed(utf8Line.c_str(), _ReturnAddress());
    const uint64_t now = NowMs();
    AdvanceSuspension(now);
    Entry e;
    SetText(e, utf8Line);
    e.key = NextKey();
    e.bornMs = now;
    e.bornSuspendedMs = g_suspendedMs;
    // The span is checked as a pair against the text the cut kept: a nick the cut reached is no
    // span at all, never a coloured tail of something else.
    if (static_cast<size_t>(nickBegin) + nickByteLen <= e.text.size()) {
        e.nickBegin = SpanAsPrefix() ? 0 : nickBegin;
        e.nickLen   = nickByteLen;
    }
    e.nickArgb = nickArgb;
    e.bodyRgb  = bodyRgb;
    e.keep     = Keep::History;
    g_store.Birth(std::move(e), "action");
}

void PushDelayed(const std::string& utf8Line, uint64_t delayMs, Keep keep, uint32_t bodyRgb) {
    l10n::sink_log::ObserveFeed(utf8Line.c_str(), _ReturnAddress());
    Pending p;
    p.text  = utf8Line;
    p.dueMs = NowMs() + delayMs;
    p.keep  = keep;
    p.bodyRgb = bodyRgb;
    g_pending.push_back(std::move(p));
}

void Tick() {
    const uint64_t now = NowMs();
    AdvanceSuspension(now);

    // Promote any delayed lines whose time has come, born now, so their TTL and fade start here
    // and their key sorts after everything already stored.
    for (auto it = g_pending.begin(); it != g_pending.end();) {
        if (now >= it->dueMs) {
            Entry e;
            SetText(e, it->text);
            e.key = NextKey();
            e.bornMs = now;
            e.bornSuspendedMs = g_suspendedMs;
            e.keep = it->keep;
            e.bodyRgb = it->bodyRgb;
            g_store.Birth(std::move(e), "delayed");
            it = g_pending.erase(it);
        } else {
            ++it;
        }
    }

    g_store.RetireExpired(now);
}

void ForEachRow(const std::function<void(const RowView&)>& fn) {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::ForEachRow)");
    auto walk = [&fn](const std::deque<Entry>& tier, bool retained) {
        for (const Entry& e : tier) {
            const std::string_view text = e.text;
            // The pushers keep nickBegin + nickLen <= text.size().
            const std::string_view nick = text.substr(e.nickBegin, e.nickLen);
            std::string_view line = text;
            if (e.nickBegin == 0) {
                size_t cut = e.nickLen;
                if (cut != 0 && text.compare(cut, 2, ": ") == 0) cut += 2;
                line = text.substr(cut);
            }
            fn(RowView{e.key, nick, line, e.nickBegin, retained, e.channel, e.tag});
        }
    };
    walk(g_store.live(), false);
    walk(g_store.retained(), true);
}

bool HoldsWire(uint32_t lineSeq) {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::HoldsWire)");
    return g_store.HoldsWire(lineSeq);
}

bool RunSelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("chat-feed selftest FAIL: %s", what);
    };

    // A store of its own, filled far below any cap, so nothing of the live one is read or written.
    Store store;
    const auto seed = [&store](uint64_t key) {
        Entry e;
        e.key = key;
        store.Seed(std::move(e));
    };
    seed(WireKey(3));
    seed(WireKey(5) | 1u);   // a line of this peer's own, made after wire line 5
    check(store.HoldsWire(3), "a held line's number is told");
    check(!store.HoldsWire(4), "a number no line has is not");
    check(!store.HoldsWire(5), "a line of the peer's own does not answer for the number it follows");
    store.ClearAll();
    check(!store.HoldsWire(3), "a dropped line's number is not told");

    if (pass == total) {
        UE_LOGI("chat-feed selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("chat-feed selftest: %d/%d checks passed", pass, total);
    return false;
}

uint32_t Revision() {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::Revision)");
    return g_store.revision();
}

uint32_t Epoch() {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::Epoch)");
    return g_epoch;
}

void ForEachLine(const std::function<void(const LineView&)>& fn) {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::ForEachLine)");
    auto walk = [&fn](const std::deque<Entry>& tier, bool live) {
        for (const Entry& e : tier)
            fn(LineView{e.key, e.text, e.nickBegin, e.nickLen, e.nickArgb, e.bodyRgb, live, e.channel, e.tag,
                        e.keep == Keep::Transient});
    };
    walk(g_store.retained(), false);
    walk(g_store.live(), true);
}

float LiveAlpha(uint64_t key) {
    UE_ASSERT_GAME_THREAD("g_store (chat_feed::LiveAlpha)");
    const uint64_t now = NowMs();
    AdvanceSuspension(now);
    for (const Entry& e : g_store.live()) {
        if (e.key != key) continue;
        const uint64_t wallAge = (now > e.bornMs) ? (now - e.bornMs) : 0;
        return ComposeAlpha(wallAge, EffectiveAgeMs(e, now));
    }
    return 0.f;
}

void SetChatOpen(bool open) {
    const bool was = g_chatOpen.exchange(open, std::memory_order_relaxed);
    if (was && !open) g_closeAtMs.store(NowMs(), std::memory_order_relaxed);
    if (!was && open) g_closeAtMs.store(0, std::memory_order_relaxed);
}

void SetRetentionFrozen(bool frozen) {
    g_retentionFrozen.store(frozen, std::memory_order_relaxed);
}

void Reset() {
    g_store.ClearAll();
    ++g_epoch;
    g_pending.clear();
    g_suspendedMs = 0;
    g_lastAdvanceMs = 0;
    g_revealLatched = false;
    g_tiebreak = 0;
    g_wireBase = 0;
}

}  // namespace coop::chat_feed
