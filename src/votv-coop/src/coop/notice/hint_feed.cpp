// coop/notice/hint_feed.cpp -- see coop/notice/hint_feed.h.

#include "coop/notice/hint_feed.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "l10n/sink_log.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/world/profile.h"
#include "ue_wrap/world/votv_lib.h"

#include <chrono>
#include <deque>
#include <intrin.h>
#include <string>
#include <utility>

namespace coop::hint_feed {
namespace {

namespace CR = ::coop::config_registry;

struct Ring {
    uint64_t    seq;
    Kind        kind;
    uint8_t     level;
    std::string text;
};

// Game thread only.
std::deque<Ring> g_ring;
uint64_t         g_nextSeq = 1;
uint64_t         g_said = 0;
uint64_t         g_toChat = 0;
uint64_t         g_queued = 0;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The reds of the drill: each read once per process, and all three off in a shipped run.
QueueConfig MakeConfig() {
    QueueConfig cfg;
    if (coop::config::ResolveFlag(CR::rows::hint_feed_no_coalesce)) cfg.windowMs = 0;
    return cfg;
}

Queue& Q() {
    static Queue q(MakeConfig());
    return q;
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

// The hint's world context: the local player in a world, and in the main menu the Start game screen, where no player exists and
// where the game's own slot-screen hints ("Could not load the slot") reach its hint feed from.
void* Context() {
    void* const local = coop::players::Registry::Get().Local();
    return local ? local : ue_wrap::save_slots_screen::MainMenuScreen();
}

// Whether the game would show a hint on this machine: its own enablePopups setting. A profile that does not answer (the main menu
// holds none) is read as on, since the game's hints are shown there.
bool GamePopupsOn() {
    static const bool ignore = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_popups);
    if (ignore) return true;
    bool on = true;
    ue_wrap::profile::ReadSettingsEnablePopups(on);
    return on;
}

bool SwitchOn() {
    static const bool ignore = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_switch);
    return ignore || coop::config::ResolveFlag(CR::rows::ui_events_as_popups);
}

uint8_t LevelOf(const Style& style, Kind kind) {
    if (style.level >= 0) return static_cast<uint8_t>(style.level > 2 ? 2 : style.level);
    return kind == Kind::Refusal ? 1 : 0;
}

coop::chat_feed::Keep KeepOf(const Style& style, Kind kind) {
    if (style.keep) return *style.keep;
    return kind == Kind::Refusal || kind == Kind::HostNotice ? coop::chat_feed::Keep::Transient
                                                              : coop::chat_feed::Keep::History;
}

void ToChat(const std::string& utf8, Kind kind, const Style& style) {
    ++g_toChat;
    if (style.peerAction) {
        coop::chat_feed::PushAction(utf8, style.nickBegin, style.nickLen, style.nickArgb);
        return;
    }
    if (style.delayMs > 0) coop::chat_feed::PushDelayed(utf8, style.delayMs, KeepOf(style, kind));
    else coop::chat_feed::Push(utf8, KeepOf(style, kind));
}

bool Raise(void* /*ctx*/, const Row& row) {
    void* const context = Context();
    std::wstring wide;
    if (!context || !coop::text::FromUtf8Strict(row.text.data(), row.text.size(), &wide)) {
        UE_LOGW("hint_feed: no place to raise \"%s\" (no local player and no menu)", row.text.c_str());
        return false;
    }
    if (!ue_wrap::votv_lib::AddHint(wide, row.level, context)) {
        UE_LOGW("hint_feed: lib_C::addHint did not run for \"%s\"", row.text.c_str());
        return false;
    }
    if (g_ring.size() >= kRingRows) g_ring.pop_front();
    g_ring.push_back(Ring{g_nextSeq++, row.kind, row.level, row.text});
    UE_LOGI("hint_feed: raised kind=%s level=%u: %s", KindName(row.kind), static_cast<unsigned>(row.level), row.text.c_str());
    return true;
}

}  // namespace

bool Say(const std::string& utf8, Kind kind, const Style& style) {
    if (utf8.empty() || kind >= Kind::kCount) return false;
    if (!ue_wrap::game_thread::IsGameThread()) {
        ue_wrap::game_thread::Post([utf8, kind, style] { Say(utf8, kind, style); });
        return true;
    }
    ++g_said;
    UE_LOGI("hint_feed: say kind=%s: %s", KindName(kind), utf8.c_str());
    if (!SwitchOn() || !GamePopupsOn()) {
        ToChat(utf8, kind, style);
        return true;
    }
    if (!Context()) {
        UE_LOGW("hint_feed: no local player and no menu to raise \"%s\" on -- the line is in the log only", utf8.c_str());
        return false;
    }
    l10n::sink_log::ObserveFeed(utf8.c_str(), _ReturnAddress());
    ++g_queued;
    Q().Add(utf8, kind, LevelOf(style, kind), style.actor, NowMs(), style.delayMs);
    return true;
}

void Tick() { Q().Tick(NowMs(), &Raise, nullptr); }

Totals Read() {
    const QueueTally& t = Q().Tally();
    Totals out;
    out.said = g_said;
    out.toChat = g_toChat;
    out.queued = g_queued;
    out.emitted = t.emitted;
    out.merged = t.merged;
    out.deduped = t.deduped;
    out.dropped = t.dropped;
    out.refused = t.refused;
    out.standing = Q().Standing();
    out.waiting = Q().Waiting();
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
