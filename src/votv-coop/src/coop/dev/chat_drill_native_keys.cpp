// coop/dev/chat_drill_native_keys.cpp -- the native arm's keyboard legs: keys, escape, focus and yield. See
// coop/dev/chat_drill_native.h.

#include "chat_drill_native_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/input/input_owner.h"
#include "coop/player/players_registry.h"
#include "ui/chat/chat_bar.h"
#include "ui/native_dialog.h"
#include "ui/mod_keys.h"
#include "ui/pause_menu_state.h"
#include "ui/window_filter.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <cmath>

namespace coop::dev::chat_drill_native::detail {
namespace {

namespace CF = coop::chat_feed;
namespace ND = ui::native_dialog;
namespace R  = ue_wrap::reflection;
namespace CE = ue_wrap::chat_emoji;

constexpr const char* kYieldTag = "chat_native_yield";
constexpr float kWalkCm = 50.f;     // a held W must have walked the player this far
constexpr float kStillCm = 1.f;     // ... and a player who does not walk has moved less than this
constexpr unsigned kWalkFrames = 600;
constexpr unsigned kWatchFrames = 60;
// Frames given to the close before the player's place is taken: a player who did not walk under the open bar has no speed to
// brake from, so these only carry the close to the pawn.
constexpr unsigned kBrakeFrames = 6;

// The local player's place, horizontal. From the drill's thread.
bool Where(float& x, float& y) {
    return Q([&] {
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !ue_wrap::engine::TryGetActorLocation(me, at)) return false;
        x = at.X;
        y = at.Y;
        return true;
    });
}

bool MovedSince(float x0, float y0, float& cm) {
    float x = 0.f, y = 0.f;
    if (!Where(x, y)) return false;
    cm = std::hypot(x - x0, y - y0);
    return true;
}

// Waits until the player stands: two places a window apart are the same.
bool StandStill() {
    for (int i = 0; i < 20; ++i) {
        float x = 0.f, y = 0.f, cm = 0.f;
        if (!Where(x, y) || !Frames(10) || !MovedSince(x, y, cm)) return Invalid("the player's place could not be read");
        if (cm < kStillCm) return true;
    }
    return Invalid("the player did not stand still");
}

// A held W walks the player and the player stops at the release: the control of every "nothing walked" here.
bool WalkControl(const char* when) {
    float x = 0.f, y = 0.f;
    if (!StandStill() || !Where(x, y)) return Invalid("no place to walk from, %s", when);
    if (!KeyDown('W')) return false;
    const bool walked = WithinFrames(kWalkFrames, [&] {
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        return me && ue_wrap::engine::TryGetActorLocation(me, at) && std::hypot(at.X - x, at.Y - y) > kWalkCm;
    });
    if (!KeyUp('W')) return false;
    if (!walked) return Invalid("a posted W does not walk this player, %s", when);
    return StandStill();
}

// The held chat key types nothing while its bar comes up, however many times it repeats.
bool HeldKeyTypesNothing() {
    const unsigned key = ui::mod_keys::ChatVk();
    if (!KeyDown(key)) return false;
    if (!WaitUntil("the chat key to put the typing bar up", [] { return ui::chat_bar::ReadForDrill().fieldActive; }))
        return false;
    for (int i = 0; i < 5; ++i)
        if (!KeyRepeat(key)) return false;
    if (!Frames(10)) return false;
    const std::string line = BarLine();
    if (!KeyUp(key) || !Frames(3)) return false;
    if (!line.empty()) return Failed("repeat_typed", "the held chat key typed %zu bytes into the line", line.size());
    return CloseBar();
}

// W is down when the bar opens and when it closes: nothing walks after the close.
bool HeldWalkKey() {
    float x = 0.f, y = 0.f, cm = 0.f;
    if (!StandStill() || !KeyDown('W')) return false;
    const bool opened = OpenBar() && Frames(30) && CloseBar();
    const bool read = opened && Frames(kBrakeFrames) && Where(x, y) && Frames(kWatchFrames) && MovedSince(x, y, cm);
    if (!KeyUp('W')) return false;
    if (!opened) return false;
    if (!read) return Invalid("the walk after the close could not be read");
    if (cm >= kStillCm) return Failed("walks_after_close", "the player walked %.0f cm after the bar closed with W held", cm);
    return true;
}

bool ChatKeyIsText() {
    if (!OpenBar()) return false;
    const size_t before = BarLine().size();
    bool owned = false;
    Q([&] { owned = !coop::input::input_owner::KeyFreeOfTextOwner(ui::mod_keys::ChatVk()); return true; });
    if (!Press(ui::mod_keys::ChatVk())) return false;
    const bool typed = WithinFrames(60, [&] { return std::string(ui::chat_bar::ReadForDrill().line).size() > before; });
    if (!typed) return Failed("t_not_typed", "the chat key did not reach the typing bar");
    if (!owned) return Failed("t_not_owned", "the chat key is free while the typing bar holds the keyboard");
    return CloseBar();
}

bool LineIs(const std::string& want, const char* code, const char* what) {
    if (WithinFrames(60, [&] { return std::string(ui::chat_bar::ReadForDrill().line) == want; })) return true;
    return Failed(code, "%s: the line holds %zu bytes, not the %zu expected", what, BarLine().size(), want.size());
}

bool StoreHolds(const std::string& part) {
    bool found = false;
    CF::ForEachLine([&](const CF::LineView& v) { found = found || v.text.find(part) != std::string_view::npos; });
    return found;
}

bool PauseOpen() { return ui::pause_menu_state::IsPauseMenuOpen(); }

}  // namespace

// Closes the pause menu the way the game's own resume does, when it is up.
bool ClosePause() {
    Q([] {
        if (!ui::pause_menu_state::IsPauseMenuOpen()) return true;
        void* const menu = ue_wrap::ui_menu::GamemodeMenu();
        void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"resume") : nullptr;
        return fn && R::CallFunction(menu, fn, nullptr);
    });
    return WithinFrames(120, [] { return !ui::pause_menu_state::IsPauseMenuOpen(); }) || Invalid("the pause menu did not close");
}

void CloseYieldDialog() {
    Q([] { ND::Close(kYieldTag); return true; });
}

bool LegKeys() {
    if (!WalkControl("before the chat")) return false;
    if (!HeldKeyTypesNothing() || !HeldWalkKey() || !ChatKeyIsText()) return false;
    return WalkControl("after the chat");
}

bool LegEscape() {
    if (!OpenBar() || !Press(VK_ESCAPE)) return false;
    if (!WithinFrames(60, [] { return !ui::chat_bar::IsOpen(); }))
        return Failed("escape_kept", "one Escape did not close the typing bar");
    if (!Frames(kWatchFrames)) return false;
    bool open = false;
    Q([&] { open = PauseOpen(); return true; });
    if (open) return Failed("pause_opened", "the Escape that closed the bar opened the pause menu too");
    if (!Press(VK_ESCAPE)) return false;
    if (!WithinFrames(120, &PauseOpen)) return Failed("no_pause", "the next Escape opened no pause menu");
    return ClosePause();
}

bool LegFocus() {
    if (!OpenBar() || !Type(L"abc") || !LineIs("abc", "typing", "typed text")) return false;
    if (!ClickAt(0.75f, 0.5f)) return false;
    if (!WithinFrames(60, [] { return ui::chat_bar::ReadForDrill().fieldActive; }))
        return Failed("focus_lost", "a click on the world left the typing bar without the keyboard");
    if (!Type(L"d") || !LineIs("abcd", "focus_lost", "after a click on the world")) return false;

    std::string name;
    Q([&] {
        if (!CE::Names().empty()) name = CE::Names().front();
        return true;
    });
    if (name.empty()) return Invalid("the emoji table holds no name to pick");
    Q([&] { ui::chat_bar::PickEmojiForDrill(name); return true; });
    if (!WithinFrames(60, [] { return std::string(ui::chat_bar::ReadForDrill().line) != "abcd"; }))
        return Failed("pick", "the picked emoji did not reach the line");
    const std::string sent = "abcd:" + name + ": e";
    if (!Type(L"e") || !LineIs(sent, "pick", "after a pick and a typed letter")) return false;

    if (!Press(VK_RETURN)) return false;
    if (!WithinFrames(60, [] { return !ui::chat_bar::IsOpen(); })) return Failed("enter", "Enter did not close the bar");
    if (!WithinFrames(120, [&] { return StoreHolds(sent); }))
        return Failed("enter", "the line Enter sent is not in the chat's store");
    if (!OpenBar() || !Press(VK_UP) || !LineIs(sent, "recall", "Up after a new opening")) return false;
    return CloseBar();
}

bool LegYield() {
    if (!OpenBar()) return false;
    Q([] {
        ND::Spec spec;
        spec.tag = kYieldTag;
        spec.title = "Chat drill";
        spec.body.push_back({"A dialog over the open chat.", ND::Tone::Body});
        ND::Button back;
        back.label = "Close";
        back.role = ND::Role::Back;
        spec.buttons.push_back(std::move(back));
        ND::Open(std::move(spec));
        return true;
    });
    if (!WithinFrames(90, [] { return !ui::chat_bar::IsOpen() && ND::IsShown(); }))
        return Failed("dialog_waits", "a dialog did not take the screen from the open typing bar");
    if (!Press(ui::mod_keys::ChatVk()) || !Frames(10)) return false;
    std::string gate;
    bool open = false;
    Q([&] {
        open = ui::chat_bar::IsOpen();
        gate = ui::window_filter::ChatOpenBlocker();
        return true;
    });
    if (open || gate.empty()) return Failed("t_over_dialog", "the chat key is not refused while a dialog is up");
    if (!Press(VK_ESCAPE)) return false;
    if (!WithinFrames(90, [] { return !ND::IsOpen(); })) return Invalid("the drill's dialog did not close");
    return Frames(5) && ReopenBar("t_dead_after_dialog") && CloseBar();
}

}  // namespace coop::dev::chat_drill_native::detail
