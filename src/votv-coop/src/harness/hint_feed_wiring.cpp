// harness/hint_feed_wiring.cpp -- see harness/hint_feed_wiring.h.

#include "harness/hint_feed_wiring.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/world/votv_lib.h"

#include <atomic>
#include <string>

namespace harness::hint_feed_wiring {
namespace {

namespace CR = ::coop::config_registry;
namespace hf = ::coop::hint_feed;

// The hint's world context: the local player in a world, and in the main menu the Start game screen, where no player exists and
// where the game's own slot-screen hints ("Could not load the slot") reach its hint feed from.
void* Context() {
    void* const local = coop::players::Registry::Get().Local();
    return local ? local : ue_wrap::save_slots_screen::MainMenuScreen();
}

coop::chat_feed::Keep KeepOf(const hf::Style& style, hf::Kind kind) {
    if (style.keep) return *style.keep == hf::Keep::Transient ? coop::chat_feed::Keep::Transient : coop::chat_feed::Keep::History;
    switch (kind) {
    case hf::Kind::Refusal:
    case hf::Kind::HostNotice:
    case hf::Kind::PlayerCheat:
        return coop::chat_feed::Keep::Transient;
    default:
        return coop::chat_feed::Keep::History;
    }
}

void Chat(const std::string& utf8, hf::Kind kind, const hf::Style& style) {
    if (style.peerAction) {
        coop::chat_feed::PushAction(utf8, style.nickBegin, style.nickLen, style.nickArgb);
        return;
    }
    if (style.delayMs > 0) coop::chat_feed::PushDelayed(utf8, style.delayMs, KeepOf(style, kind));
    else coop::chat_feed::Push(utf8, KeepOf(style, kind));
}

bool CanRaise() { return Context() != nullptr; }

bool Raise(const std::string& utf8, uint8_t level) {
    void* const context = Context();
    std::wstring wide;
    if (!context || !coop::text::FromUtf8Strict(utf8.data(), utf8.size(), &wide)) return false;
    return ue_wrap::votv_lib::AddHint(wide, level, context);
}

// The player's switch, kept here and refreshed when its row changes (the config layer's notification, which Settings' write and a
// reset both send): a Say never reads the ini. The drill's reds are fixed for the process and read once at Install.
std::atomic<bool> g_switchOn{true};
bool              g_ignoreSwitch = false;
bool              g_ignorePopups = false;
bool              g_noCoalesce = false;

void OnSwitchChanged() {
    g_switchOn.store(coop::config::ResolveFlag(CR::rows::ui_events_as_popups), std::memory_order_relaxed);
}

hf::Policy PolicyNow() {
    hf::Policy p;
    p.switchOn = g_switchOn.load(std::memory_order_relaxed);
    p.popups = g_ignoreSwitch || p.switchOn;
    p.ignoreGamePopups = g_ignorePopups;
    p.noCoalesce = g_noCoalesce;
    return p;
}

}  // namespace

void Install() {
    g_ignoreSwitch = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_switch);
    g_ignorePopups = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_popups);
    g_noCoalesce = coop::config::ResolveFlag(CR::rows::hint_feed_no_coalesce);
    coop::config::Subscribe(CR::rows::ui_events_as_popups, &OnSwitchChanged);   // before the first read, so a set in between is delivered
    OnSwitchChanged();
    hf::Wiring w;
    w.chat = &Chat;
    w.canRaise = &CanRaise;
    w.raise = &Raise;
    w.policy = &PolicyNow;
    hf::Wire(w);
}

}  // namespace harness::hint_feed_wiring
