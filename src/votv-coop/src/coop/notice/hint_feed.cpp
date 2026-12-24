// coop/notice/hint_feed.cpp -- see coop/notice/hint_feed.h.

#include "coop/notice/hint_feed.h"

#include "l10n/sink_log.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/profile.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <intrin.h>
#include <iterator>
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
KindTally        g_byKind[static_cast<size_t>(Kind::kCount)];

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

const char* KindName(Kind k) {
    switch (k) {
    case Kind::Join:        return "join";
    case Kind::Leave:       return "leave";
    case Kind::Connecting:  return "connecting";
    case Kind::Skin:        return "skin";
    case Kind::SharedWork:  return "shared-work";
    case Kind::HostRest:    return "host-rest";
    case Kind::RuleChange:  return "rule-change";
    case Kind::PlayerCheat: return "player-cheat";
    case Kind::Refusal:     return "refusal";
    case Kind::HostNotice:  return "host-notice";
    case Kind::Confirm:     return "confirm";
    case Kind::Notice:      return "notice";
    case Kind::kCount:      break;
    }
    return "?";
}

// Whether the game would show a hint on this machine: its own enablePopups setting. A profile that does not answer (the main menu
// holds none) is read as the game's default, popups on, and said once; the line is never dropped for it.
bool GamePopupsOn(const Policy& policy) {
    if (policy.ignoreGamePopups) return true;
    bool on = true;
    if (!ue_wrap::profile::ReadSettingsEnablePopups(on)) {
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGI("hint_feed: the game's profile does not answer enablePopups here (no world, as at the main menu); using its default, on");
        }
        return true;
    }
    return on;
}

uint8_t LevelOf(const Style& style, Kind kind) {
    if (style.level >= 0) return static_cast<uint8_t>(style.level > 2 ? 2 : style.level);
    return kind == Kind::Refusal ? 1 : 0;
}

// A chat row holds one short line, so each line of the text is a row of its own.
void ToChat(const std::string& utf8, Kind kind, const Style& style) {
    ++g_toChat;
    for (size_t from = 0; from <= utf8.size();) {
        const size_t end = std::min(utf8.find('\n', from), utf8.size());
        if (end > from) g_wiring.chat(utf8.substr(from, end - from), kind, style);
        from = end + 1;
    }
}

// A row's turn: the hint feed's row, or, when the game's context is gone or the hint did not run, the chat line the row would
// have been (the delay it waited is already served).
bool Raise(void* /*ctx*/, const Row& row) {
    if (!g_wiring.canRaise() || !g_wiring.raise(row.text, row.level)) {
        UE_LOGW("hint_feed: no row raised (no local player and no menu, or lib_C::addHint did not run); in the chat instead: %s",
                ue_wrap::log::Text(row.text).c_str());
        Style style = row.style;
        style.delayMs = 0;
        ToChat(row.text, row.kind, style);
        return false;
    }
    if (g_ring.size() >= kRingRows) g_ring.pop_front();
    g_ring.push_back(Ring{g_nextSeq++, row.kind, row.level, row.text});
    UE_LOGI("hint_feed: raised kind=%s level=%u: %s", KindName(row.kind), static_cast<unsigned>(row.level), ue_wrap::log::Text(row.text).c_str());
    return true;
}

// A row that waited past its bound without a free place: the chat line it would have been, so a line is never lost.
void Late(void* /*ctx*/, const Row& row) {
    UE_LOGI("hint_feed: a row waited past its bound without a free place, in the chat instead, kind=%s: %s", KindName(row.kind),
            ue_wrap::log::Text(row.text).c_str());
    Style style = row.style;
    style.delayMs = 0;
    ToChat(row.text, row.kind, style);
}

}  // namespace

void Wire(const Wiring& wiring) {
    if (!wiring.chat || !wiring.canRaise || !wiring.raise || !wiring.policy || !wiring.placeOf || !wiring.chosen) {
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
    // Each line is logged once: here when it does not become a hint row, and by its row when it does.
    if (!g_wired) {
        UE_LOGW("hint_feed: not wired yet -- the line is in the log only (%s): %s", KindName(kind), ue_wrap::log::Text(utf8).c_str());
        return false;
    }
    KindTally& tally = g_byKind[static_cast<size_t>(kind)];
    const Place place = g_wiring.placeOf(kind);
    const bool forced = place == Place::Hidden && style.chatIfHidden;
    if ((place == Place::Hidden && !forced) || place == Place::Silenced) {
        ++(place == Place::Silenced ? tally.silenced : tally.hidden);
        UE_LOGI("hint_feed: held kind=%s (%s): %s", KindName(kind),
                place == Place::Silenced ? "the host's rule" : "this player's choice", ue_wrap::log::Text(utf8).c_str());
        return true;
    }
    const Policy policy = g_wiring.policy();
    if (place == Place::Chat || forced || !GamePopupsOn(policy)) {
        ++tally.chat;
        UE_LOGI("hint_feed: say kind=%s, in the chat by the settings: %s", KindName(kind), ue_wrap::log::Text(utf8).c_str());
        ToChat(utf8, kind, style);
        return true;
    }
    if (!g_wiring.canRaise()) {
        ++tally.chat;
        UE_LOGI("hint_feed: say kind=%s, no hint context (no local player and no menu), in the chat: %s", KindName(kind),
                ue_wrap::log::Text(utf8).c_str());
        ToChat(utf8, kind, style);
        return true;
    }
    l10n::sink_log::ObserveFeed(utf8.c_str(), _ReturnAddress());
    ++tally.popup;
    ++g_queued;
    g_queue->Add(utf8, kind, LevelOf(style, kind), style, NowMs());
    return true;
}

void Tick() {
    if (g_wired) g_queue->Tick(NowMs(), &Raise, &Late, nullptr);
}

void Reset() {
    if (!ue_wrap::game_thread::IsGameThread()) {
        ue_wrap::game_thread::Post([] { Reset(); });
        return;
    }
    if (g_wired) g_queue->Clear();
}

Place PlaceNow(Kind kind) { return g_wired && kind < Kind::kCount ? g_wiring.chosen(kind) : Place::Popup; }

Totals Read() {
    Totals out;
    out.said = g_said;
    out.toChat = g_toChat;
    out.queued = g_queued;
    std::copy(std::begin(g_byKind), std::end(g_byKind), std::begin(out.byKind));
    if (!g_wired) return out;
    const QueueTally& t = g_queue->Tally();
    out.emitted = t.emitted;
    out.merged = t.merged;
    out.deduped = t.deduped;
    out.late = t.late;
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
