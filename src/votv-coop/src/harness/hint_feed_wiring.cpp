// harness/hint_feed_wiring.cpp -- see harness/hint_feed_wiring.h.

#include "harness/hint_feed_wiring.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/message_rules.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/hint_rows.h"
#include "ue_wrap/world/votv_lib.h"

#include <atomic>
#include <iterator>
#include <string>
#include <string_view>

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

bool g_ignoreColours = false;   // the drill's red, read once at Install

void Chat(const std::string& utf8, hf::Kind kind, const hf::Style& style) {
    const uint32_t rgb = g_ignoreColours ? 0 : hf::ChatColourOf(kind);
    if (style.peerAction) {
        coop::chat_feed::PushAction(utf8, style.nickBegin, style.nickLen, style.nickArgb, rgb);
        return;
    }
    if (style.delayMs > 0) coop::chat_feed::PushDelayed(utf8, style.delayMs, KeepOf(style, kind), rgb);
    else coop::chat_feed::Push(utf8, KeepOf(style, kind), rgb);
}

bool CanRaise() { return Context() != nullptr; }

bool Raise(const std::string& utf8, uint8_t level) {
    void* const context = Context();
    std::wstring wide;
    if (!context || !coop::text::FromUtf8Strict(utf8.data(), utf8.size(), &wide)) return false;
    return ue_wrap::votv_lib::AddHint(wide, level, context);
}

constexpr size_t kKindCount = static_cast<size_t>(hf::Kind::kCount);

// One entry per Kind, in its order: the player's row for it. The host's rule that can silence it is config::HostRowOf's.
constexpr const CR::EnumRow* kKinds[] = {
    &CR::rows::ui_messages_joins,             // Join
    &CR::rows::ui_messages_joins,             // Leave
    &CR::rows::ui_messages_connecting,        // Connecting
    &CR::rows::ui_messages_skins,             // Skin
    &CR::rows::ui_messages_shared_work,       // SharedWork
    &CR::rows::ui_messages_host_rest,         // HostRest
    &CR::rows::ui_messages_rules,             // RuleChange
    &CR::rows::ui_messages_cheats,            // PlayerCheat
    &CR::rows::ui_messages_answers,           // Refusal
    &CR::rows::ui_messages_answers,           // HostNotice
    &CR::rows::ui_messages_answers,           // Confirm
    &CR::rows::ui_messages_answers,           // Notice
};
static_assert(std::size(kKinds) == kKindCount, "one entry per Kind, in its order");

// The place the two columns give: the host's rule wins over the player's choice.
// Source filters on the client alone (hud_basechat.cpp, cl_chatfilters); the host's rule on top of the choice is ours.
hf::Place PlaceFrom(bool hostOn, std::string_view choice) {
    if (!hostOn) return hf::Place::Silenced;
    if (choice == "off") return hf::Place::Hidden;
    return choice == "chat" ? hf::Place::Chat : hf::Place::Popup;
}

// Each Kind's place, kept here and refreshed when one of its rows changes (the config layer's notification, which Settings' write,
// a reset and a host's value arriving all send): a Say never reads the ini. The drill's reds are fixed for the process and read
// once at Install.
std::atomic<hf::Place> g_places[kKindCount];
bool                   g_ignoreChoice = false;
bool                   g_ignorePopups = false;
bool                   g_noCoalesce = false;

void RefreshPlaces() {
    // Several Kinds share a row, and a read of a row can open the ini: each distinct row is read once.
    std::string        choice[kKindCount];
    bool               hostOn[kKindCount];
    const CR::FlagRow* rule[kKindCount];
    for (size_t i = 0; i < kKindCount; ++i) {
        const CR::EnumRow* const player = kKinds[i];
        rule[i] = coop::config::HostRowOf(*player);
        size_t p = 0, h = 0;
        while (kKinds[p] != player) ++p;
        while (rule[h] != rule[i]) ++h;
        choice[i] = p < i ? choice[p] : coop::config::ResolveEnum(*player);
        hostOn[i] = h < i ? hostOn[h] : (!rule[i] || coop::config::ResolveFlag(*rule[i]));
        g_places[i].store(PlaceFrom(hostOn[i], choice[i]), std::memory_order_relaxed);
    }
}

hf::Place ChosenPlace(hf::Kind kind) { return g_places[static_cast<size_t>(kind)].load(std::memory_order_relaxed); }

// What a Say takes: the drill's red that ignores both columns folded in.
hf::Place PlaceOf(hf::Kind kind) { return g_ignoreChoice ? hf::Place::Popup : ChosenPlace(kind); }

hf::Policy PolicyNow() {
    hf::Policy p;
    p.ignoreGamePopups = g_ignorePopups;
    p.noCoalesce = g_noCoalesce;
    return p;
}

}  // namespace

bool RunSelftest() {
    static const bool s_passed = [] {
        int checks = 0, failed = 0;
        auto ok = [&](bool cond, const char* what) {
            ++checks;
            if (!cond) {
                ++failed;
                UE_LOGE("hint_places selftest: FAIL -- %s", what);
            }
        };
        const auto rowOf = [](hf::Kind kind) -> const CR::EnumRow& { return *kKinds[static_cast<size_t>(kind)]; };
        for (const CR::EnumRow* const player : kKinds) ok(player != nullptr, "every kind has a player's row");
        // The answers: no host row, and whatever their row is given, it reads as a popup or a chat line.
        for (const hf::Kind kind : {hf::Kind::Refusal, hf::Kind::HostNotice, hf::Kind::Confirm, hf::Kind::Notice}) {
            ok(!coop::config::HostRowOf(rowOf(kind)), "an answer kind has no host's rule");
            for (const char* token : {"popup", "chat", "off", "", "nonsense"}) {
                const hf::Place p = PlaceFrom(true, coop::config::ResolvedText(*rowOf(kind).row, token));
                ok(p == hf::Place::Popup || p == hf::Place::Chat, "an answer kind is never hidden or silenced");
            }
        }
        // No rule of the host silences the line of a changed rule or of a cheat.
        ok(!coop::config::HostRowOf(rowOf(hf::Kind::RuleChange)) && !coop::config::HostRowOf(rowOf(hf::Kind::PlayerCheat)),
           "no host's rule silences a changed rule or a cheat");
        const CR::EnumRow& join = rowOf(hf::Kind::Join);
        ok(PlaceFrom(true, coop::config::ResolvedText(*join.row, "off")) == hf::Place::Hidden, "off hides");
        ok(PlaceFrom(true, coop::config::ResolvedText(*join.row, "chat")) == hf::Place::Chat, "chat is the chat");
        ok(PlaceFrom(false, "popup") == hf::Place::Silenced && PlaceFrom(false, "off") == hf::Place::Silenced,
           "the host's rule wins over the choice");
        if (failed == 0) UE_LOGI("hint_places selftest: ALL PASS (%d checks)", checks);
        else UE_LOGE("hint_places selftest: %d/%d checks FAILED", failed, checks);
        return failed == 0;
    }();
    return s_passed;
}

void Install() {
    g_ignoreChoice = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_choice);
    g_ignorePopups = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_popups);
    g_noCoalesce = coop::config::ResolveFlag(CR::rows::hint_feed_no_coalesce);
    g_ignoreColours = coop::config::ResolveFlag(CR::rows::hint_feed_ignore_colours);
    ue_wrap::hint_rows::SetLayOutOff(coop::config::ResolveFlag(CR::rows::hint_row_layout_off));
    // Before the first read, so a set in between is delivered; a repeat is a no-op.
    for (const CR::EnumRow* const player : kKinds) {
        coop::config::Subscribe(*player, &RefreshPlaces);
        if (const CR::FlagRow* rule = coop::config::HostRowOf(*player)) coop::config::Subscribe(*rule, &RefreshPlaces);
    }
    RefreshPlaces();
    hf::Wiring w;
    w.chat = &Chat;
    w.canRaise = &CanRaise;
    w.raise = &Raise;
    w.policy = &PolicyNow;
    w.placeOf = &PlaceOf;
    w.chosen = &ChosenPlace;
    hf::Wire(w);
}

}  // namespace harness::hint_feed_wiring
