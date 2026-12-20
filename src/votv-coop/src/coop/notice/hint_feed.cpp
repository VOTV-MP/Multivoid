// coop/notice/hint_feed.cpp -- see coop/notice/hint_feed.h.

#include "coop/notice/hint_feed.h"

#include "l10n/sink_log.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/profile.h"

#include <chrono>
#include <deque>
#include <intrin.h>
#include <string>
#include <utility>

namespace coop::hint_feed {
namespace {

struct Ring {
    uint64_t    seq;
    Kind        kind;
    uint8_t     level;
    std::string text;
};

// Game thread only.
Wiring           g_wiring;
bool             g_wired = false;
std::optional<Queue> g_queue;
std::deque<Ring> g_ring;
uint64_t         g_nextSeq = 1;
uint64_t         g_said = 0;
uint64_t         g_toChat = 0;
uint64_t         g_queued = 0;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

const char* KindName(Kind k) {
    switch (k) {
    case Kind::Join:       return "join";
    case Kind::Leave:      return "leave";
    case Kind::Presence:   return "presence";
    case Kind::Refusal:    return "refusal";
    case Kind::HostNotice: return "host-notice";
    case Kind::kCount:     break;
    }
    return "?";
}

// Whether the game would show a hint on this machine: its own enablePopups setting. A profile that does not answer (the main menu
// holds none) is read as on, since the game's hints are shown there.
bool GamePopupsOn(const Policy& policy) {
    if (policy.ignoreGamePopups) return true;
    bool on = true;
    ue_wrap::profile::ReadSettingsEnablePopups(on);
    return on;
}

uint8_t LevelOf(const Style& style, Kind kind) {
    if (style.level >= 0) return static_cast<uint8_t>(style.level > 2 ? 2 : style.level);
    return kind == Kind::Refusal ? 1 : 0;
}

bool Raise(void* /*ctx*/, const Row& row) {
    if (!g_wiring.canRaise() || !g_wiring.raise(row.text, row.level)) {
        UE_LOGW("hint_feed: no row raised for \"%s\" (no local player and no menu, or lib_C::addHint did not run)", row.text.c_str());
        return false;
    }
    if (g_ring.size() >= kRingRows) g_ring.pop_front();
    g_ring.push_back(Ring{g_nextSeq++, row.kind, row.level, row.text});
    UE_LOGI("hint_feed: raised kind=%s level=%u: %s", KindName(row.kind), static_cast<unsigned>(row.level), row.text.c_str());
    return true;
}

}  // namespace

void Wire(const Wiring& wiring) {
    if (!wiring.chat || !wiring.canRaise || !wiring.raise || !wiring.policy) {
        UE_LOGE("hint_feed: Wire with a missing function; the feed stays unwired");
        return;
    }
    g_wiring = wiring;
    QueueConfig cfg;
    if (wiring.policy().noCoalesce) cfg.windowMs = 0;
    g_queue.emplace(cfg);
    g_wired = true;
}

bool Say(const std::string& utf8, Kind kind, const Style& style) {
    if (utf8.empty() || kind >= Kind::kCount) return false;
    if (!ue_wrap::game_thread::IsGameThread()) {
        ue_wrap::game_thread::Post([utf8, kind, style] { Say(utf8, kind, style); });
        return true;
    }
    ++g_said;
    UE_LOGI("hint_feed: say kind=%s: %s", KindName(kind), utf8.c_str());
    if (!g_wired) {
        UE_LOGW("hint_feed: not wired yet -- the line is in the log only");
        return false;
    }
    const Policy policy = g_wiring.policy();
    if (!policy.popups || !GamePopupsOn(policy)) {
        ++g_toChat;
        g_wiring.chat(utf8, kind, style);
        return true;
    }
    if (!g_wiring.canRaise()) {
        UE_LOGW("hint_feed: no local player and no menu to raise \"%s\" on -- the line is in the log only", utf8.c_str());
        return false;
    }
    l10n::sink_log::ObserveFeed(utf8.c_str(), _ReturnAddress());
    ++g_queued;
    g_queue->Add(utf8, kind, LevelOf(style, kind), style.actor, NowMs(), style.delayMs);
    return true;
}

void Tick() {
    if (g_wired) g_queue->Tick(NowMs(), &Raise, nullptr);
}

Totals Read() {
    Totals out;
    out.said = g_said;
    out.toChat = g_toChat;
    out.queued = g_queued;
    if (!g_wired) return out;
    const QueueTally& t = g_queue->Tally();
    out.emitted = t.emitted;
    out.merged = t.merged;
    out.deduped = t.deduped;
    out.dropped = t.dropped;
    out.refused = t.refused;
    out.standing = g_queue->Standing();
    out.waiting = g_queue->Waiting();
    return out;
}

void ForEachEmitted(const std::function<void(const EmittedRow&)>& fn) {
    for (const Ring& r : g_ring) fn(EmittedRow{r.seq, r.kind, r.level, r.text});
}

int CountEmitted(std::string_view needle, uint64_t afterSeq) {
    int n = 0;
    for (const Ring& r : g_ring)
        if (r.seq > afterSeq && r.text.find(needle) != std::string::npos) ++n;
    return n;
}

uint64_t NewestSeq() { return g_ring.empty() ? 0 : g_ring.back().seq; }

}  // namespace coop::hint_feed
