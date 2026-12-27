// coop/dev/skins_screen_drill_press.cpp -- see coop/dev/skins_screen_drill_detail.h.

#include "skins_screen_drill_detail.h"

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)

#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/skins_screen/skins_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <cwchar>
#include <optional>
#include <vector>

namespace coop::dev::skins_screen_drill::detail {
namespace {

namespace LIB = coop::skin_file::library;
namespace SD  = ui::skins_screen::dev;
namespace ND  = ui::native_dialog;
namespace NS  = ui::native_screen;
namespace PC  = coop::dev::posted_click;
namespace TU  = coop::dev::drill_turns;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace V   = ui::skins_view;

constexpr uint64_t kBoundMs = 90000;     // a click's bound: past it the drill says INVALID
constexpr uint32_t kMenuPasses = 3;      // main menu ticks by which a posted message has been taken in

// The posted press on the widget `widgetOf` names, as a hand presses it, to the end of the click's handling.
bool Click(const char* what, const std::function<void*()>& widgetOf) {
    enum class S { Aim, Down, Land, Handled };
    PC::Aim aim;
    S state = S::Aim;
    bool done = false;
    OnGame([] { ui::native_pointer::Hold(); });
    const uint64_t start = ::GetTickCount64();
    while (!done && !TU::Over()) {
        if (::GetTickCount64() - start > kBoundMs) {
            TU::Invalid("timed out waiting for the click on %hs", what);
            break;
        }
        OnGame([&] {
            // The widget is asked for only until the button is let go: a window that closes at the click takes it along.
            if (state == S::Handled) {
                if (PC::ClickHandled(aim)) {
                    if (const char* lost = PC::LostClick(false)) TU::Invalid("%hs: %hs", what, lost);
                    else done = true;
                }
                return;
            }
            void* const widget = widgetOf();
            if (!widget) {
                TU::Fail("there is no %hs to press", what);
                return;
            }
            switch (state) {
            case S::Aim:
                switch (PC::AimAtWidget(aim, widget)) {
                case PC::Aimed::Wait:     break;
                case PC::Aimed::NoWindow: TU::Invalid("the game window was not found to post to"); break;
                case PC::Aimed::Covered:  TU::Invalid("%hs: %hs", what, PC::kCoveredText); break;
                case PC::Aimed::On:       state = S::Down; break;
                }
                break;
            case S::Down:
                switch (PC::PostDown(aim, widget)) {
                case PC::Pressed::Sent:     state = S::Land; break;
                case PC::Pressed::Moved:    state = S::Aim; break;
                case PC::Pressed::NoWindow: TU::Invalid("the game window was not found to post to"); break;
                }
                break;
            case S::Land:
                switch (PC::AwaitPress(aim, widget, what)) {
                case PC::Landing::Wait:   break;
                case PC::Landing::Landed:
                    if (PC::PostUp(aim)) state = S::Handled;
                    else TU::Invalid("the game window was not found to post to");
                    break;
                case PC::Landing::Lost:   state = S::Aim; break;
                case PC::Landing::GaveUp: TU::Invalid("%hs: %hs", what, PC::kNeverPressedText); break;
                }
                break;
            case S::Handled: break;   // answered above
            }
        });
        ::Sleep(30);
    }
    OnGame([] { ui::native_pointer::Release(); });
    return done && !TU::Over();
}

}  // namespace

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

bool OnGame(const std::function<void()>& fn) {
    if (TU::OnGT(fn)) return true;
    TU::Invalid("a game-thread task faulted");
    return false;
}

// ---- waits ----------------------------------------------------------------------------------------------------------

// Two round trips: whatever was posted to the game thread before this call has run when it returns.
void Drain() {
    OnGame([] {});
    OnGame([] {});
}

bool WaitFor(const char* what, int seconds, const std::function<bool()>& pred) {
    if (TU::Poll(what, seconds, pred)) return true;
    TU::Invalid("timed out waiting for %hs", what);
    return false;
}

bool AllRead() {
    if (LIB::Walking()) return false;
    for (const LIB::Entry& e : LIB::Entries())
        if (e.state == LIB::State::Checking) return false;
    return true;
}

// The folder read again, and whoever listens told.
bool Walk() {
    OnGame([] { coop::file_skins::Refresh(); });
    if (!WaitFor("the skin folder to be read", 180, &AllRead)) return false;
    Drain();
    return true;
}

// Main menu ticks have passed, by which a message posted before this call has been taken in.
bool MenuTicked() {
    const uint32_t before = coop::multiplayer_menu::MenuPasses();
    return WaitFor("the main menu to tick", 60,
                   [before] { return coop::multiplayer_menu::MenuPasses() >= before + kMenuPasses; });
}

// ---- presses --------------------------------------------------------------------------------------------------------

bool Press(SD::Part part, const char* what) {
    return Click(what, [part] { return SD::PartNow(part); });
}

bool PressTile(const std::string& key) {
    return Click("tile", [key] { return SD::TileButton(key); });
}

bool PressWidget(const char* what, const std::function<void*()>& widgetOf) { return Click(what, widgetOf); }

// A button of the dialog up, pressed once it takes clicks; ends when the dialog is gone.
bool Answer(ND::Role role, const char* what) {
    if (!WaitFor("the dialog to take clicks", 60, [] { return ND::IsShown() && ND::TakesClicks(); })) return false;
    if (!Click(what, [role] { return ND::ButtonWidget(role); })) return false;
    return WaitFor("the dialog to close", 60, [] { return !ND::IsOpen(); });
}

// ---- what the screen shows (game thread) ----------------------------------------------------------------------------

bool PartShown(SD::Part part) {
    void* const widget = SD::PartNow(part);
    return widget && U::WidgetVisibility(widget) != std::optional<uint8_t>(1);
}

// The key of the listed tile labelled `label`, empty for none.
std::string KeyOfLabel(const std::string& label) {
    for (const V::Row& row : SD::Rows())
        for (const V::Tile& t : row.tiles)
            if (t.label == label) return V::KeyOf(t);
    return {};
}

// The key of the listed tile of the file `leaf`, empty for none.
std::string KeyOfFile(const std::string& leaf) {
    for (const V::Row& row : SD::Rows())
        for (const V::Tile& t : row.tiles)
            if (t.file == leaf) return V::KeyOf(t);
    return {};
}

bool Listed(const std::string& key) { return V::TileOf(SD::Rows(), key) != nullptr; }

// The tile of `key` is drawn with its label.
bool Drawn(const std::string& key, bool* worn) {
    const V::Tile* const tile = V::TileOf(SD::Rows(), key);
    if (!tile || !SD::TileButton(key)) return false;
    std::wstring name;
    bool marked = false;
    const std::string label = tile->kind == V::Kind::Add ? std::string(l10n::T("Add a skin")) : tile->label;
    if (!SD::TileDrawn(key, name, marked) || name != Wide(label)) return false;
    if (worn) *worn = marked;
    return true;
}

// Exactly the tile of `key` is marked worn, in the list and on its tile.
bool MarkedOnly(const std::string& key) {
    int marked = 0;
    bool own = false;
    for (const V::Row& row : SD::Rows())
        for (const V::Tile& t : row.tiles)
            if (t.worn) {
                ++marked;
                own = ::_stricmp(V::KeyOf(t).c_str(), key.c_str()) == 0;
            }
    bool drawn = false;
    return marked == 1 && own && Drawn(key, &drawn) && drawn;
}

// Why the menu line is not as it must be, empty when it is.
std::string EntryFault(void* menu) {
    void* const button = SD::PartNow(SD::Part::Entry);
    if (!menu || !button) return "the menu has no Skins line";
    void* const help = NS::DonorField(menu, L"button_Help");
    void* const parent = NS::ReadPtr(NS::ReadPtr(help, static_cast<int32_t>(P::off::UWidget_Slot)),
                                     static_cast<int32_t>(P::off::UPanelSlot_Parent));
    if (!help || !parent || U::IndexOfChild(parent, button) + 1 != U::IndexOfChild(parent, help))
        return "the Skins line is not right above Help & Info";
    if (U::WidgetVisibility(button) == std::optional<uint8_t>(1)) return "the Skins line is collapsed";
    void* const label = U::ChildAt(button, 0);
    if (!label) return "the Skins line has no label";
    const float* const c = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(label) +
                                                          P::off::UTextBlock_ColorAndOpacity);
    if (!(c[0] > 0.6f && c[1] > 0.5f && c[2] < 0.4f)) return "the Skins line is not yellow";
    return {};
}

// Why the list is not the registry's skins and the folder's files, each under its group and on its tile; empty when it is.
std::string TilesFault() {
    const std::vector<V::Row>& rows = SD::Rows();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].head != (i == 0 || rows[i - 1].group != rows[i].group)) return "a group's heading is not on its first row";
    const auto in = [&rows](const std::string& key, coop::skins::Group group) {
        for (const V::Row& row : rows)
            for (const V::Tile& t : row.tiles)
                if (::_stricmp(V::KeyOf(t).c_str(), key.c_str()) == 0) return row.group == group;
        return false;
    };
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        if (!in(e.name, coop::skins::GroupOf(e.name))) return "the registry's skin '" + e.name + "' has no tile in its group";
    for (const LIB::Entry& e : LIB::Entries()) {
        const std::string key = e.name.empty() ? "file:" + e.file : e.name;
        if (!Listed(key)) return "the file '" + e.file + "' has no tile";
    }
    std::vector<std::string> keys;   // the drawing below binds rows, so the keys are taken first
    for (const V::Row& row : rows)
        for (const V::Tile& t : row.tiles) keys.push_back(V::KeyOf(t));
    for (const std::string& key : keys)
        if (!Drawn(key)) return "the tile of '" + key + "' is not drawn with its name";
    return {};
}

HWND FileWindow() {
    struct Search {
        HWND owner;
        HWND found;
    } search{coop::dev::game_window::GameWindow(), nullptr};
    if (!search.owner) return nullptr;
    ::EnumWindows(
        [](HWND w, LPARAM param) -> BOOL {
            auto& s = *reinterpret_cast<Search*>(param);
            wchar_t cls[16] = L"";
            if (::GetWindow(w, GW_OWNER) != s.owner || !::IsWindowVisible(w) || !::GetClassNameW(w, cls, 16) ||
                std::wcscmp(cls, L"#32770") != 0)
                return TRUE;
            s.found = w;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

}  // namespace coop::dev::skins_screen_drill::detail
