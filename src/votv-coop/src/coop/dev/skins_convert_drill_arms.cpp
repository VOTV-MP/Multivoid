// coop/dev/skins_convert_drill_arms.cpp -- the drill's arms for a person's eye and for Windows' own window: pictures and
// window. See coop/dev/skins_convert_drill.h.

#include "drill_turns.h"  // the verdict and the game-thread waits (src-local)
#include "skins_convert_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "l10n/l10n.h"
#include "ui/skin_thumbs.h"
#include "ui/skins_screen/convert_list.h"
#include "ui/skins_screen/skins_screen.h"

#include <cstring>

namespace coop::dev::skins_convert_drill::detail {
namespace {

namespace CF  = coop::config;
namespace CR  = coop::config_registry;
namespace CL  = ui::convert_list;
namespace fs  = std::filesystem;
namespace SS  = ui::skins_screen;
namespace SD  = ui::skins_screen::dev;
namespace sd  = coop::dev::skins_screen_drill::detail;
namespace TU  = coop::dev::drill_turns;

constexpr DWORD kShotHoldMs = 2500;      // the rig's capture of a `rig: SHOT` line
constexpr DWORD kWindowStandMs = 20000;  // Windows' window stands this long for a photograph

bool Check(const std::function<std::string()>& fault) {
    std::string why;
    if (!sd::OnGame([&] { why = fault(); })) return false;
    if (why.empty()) return !TU::Over();
    TU::Fail("%hs", why.c_str());
    return false;
}

bool Baked() {
    sd::Drain();
    return sd::WaitFor("the pictures", 300, [] { return ui::skin_thumbs::Pending() == 0; });
}

bool Escape() {
    sd::OnGame([] { coop::dev::game_window::PostKeyPress(VK_ESCAPE); });
    if (!sd::MenuTicked()) return false;
    return Check([] { return SS::IsOpen() ? std::string("Escape did not close the screen") : std::string(); });
}

// The list empty and the drill's skins gone, so that each language starts from the same tab.
bool Empty() {
    sd::OnGame([] {
        std::vector<uint32_t> ids;
        for (const CL::Row& row : CL::Rows()) ids.push_back(row.id);
        for (const uint32_t id : ids) CL::Remove(id);
    });
    sd::TakeOut();
    return sd::Walk();
}

// A second model, byte for byte the first under another name, so that it is a model of its own.
bool Copy(const Models& models, const wchar_t* stem, fs::path& out) {
    out = models.dir / (std::wstring(stem) + L".mdl");
    std::error_code ec;
    fs::copy_file(models.good, out, fs::copy_options::overwrite_existing, ec);
    if (!ec)
        fs::copy_file(models.textures, models.dir / (std::wstring(stem) + L"T.mdl"), fs::copy_options::overwrite_existing,
                      ec);
    if (!ec) return true;
    TU::Invalid("a copy of the model could not be written");
    return false;
}

// The game's window of files: a dialog of this process owned by the game's window.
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

}  // namespace

bool PictureSteps(const Models& models) {
    fs::path two, waiting;
    if (!Copy(models, L"mvdrill_two", two) || !Copy(models, L"mvdrill_wait", waiting)) return false;
    for (const char* lang : {"en", "ru", "zh_CN"}) {
        const std::string tag = std::string("convert-") + lang + "-";
        const bool english = std::strcmp(lang, "en") == 0;
        TU::StepIs(tag + "pictures");
        if (!Empty()) return false;
        sd::OnGame([&] { CF::SetValue(CR::rows::ui_language, lang); });
        if (!sd::WaitFor("the language", 60,
                         [&] { return std::strcmp(l10n::ActiveLocale(), english ? "" : lang) == 0; }) ||
            !sd::MenuTicked() || !OpenTab())
            return false;
        sd::Shot(tag + "empty", kShotHoldMs);
        if (!Choose({models.good.wstring(), models.broken.wstring()}, 2)) return false;
        if (!sd::Press(SD::Part::Convert, "Convert") || !sd::WaitFor("the orders' answers", 300, &AllAnswered))
            return false;
        if (!Choose({two.wstring(), waiting.wstring()}, 4)) return false;
        const uint32_t made = RowId(0), refused = RowId(1);
        if (!PressRow(made) || !Baked()) return false;
        sd::Shot(tag + "made", kShotHoldMs);
        if (!PressRow(refused)) return false;
        sd::Shot(tag + "refused", kShotHoldMs);
        if (!Escape()) return false;
        TU::StepPassed();
    }
    return Empty();
}

bool WindowSteps() {
    TU::StepIs("window-open");
    if (!OpenTab() || !sd::Press(SD::Part::Choose, "Choose files")) return false;
    HWND window = nullptr;
    if (!sd::WaitFor("Windows' window for files", 60, [&] { return (window = FileWindow()) != nullptr; })) return false;
    TU::StepPassed();

    TU::StepIs("window-close");
    sd::Shot("convert-window", kWindowStandMs);
    ::PostMessageW(window, WM_CLOSE, 0, 0);
    if (!sd::WaitFor("the window to close", 60, [] { return !FileWindow(); }) || !sd::MenuTicked()) return false;
    TU::StepPassed();

    TU::StepIs("window-after");
    if (!sd::Press(SD::Part::MineTab, "the tab My skins")) return false;
    if (!Check([] {
            return SS::IsOpen() && !SD::ConvertShown()
                       ? std::string()
                       : std::string("after the file window closed a click does not reach the screen");
        }))
        return false;
    TU::StepPassed();
    return Escape();
}

}  // namespace coop::dev::skins_convert_drill::detail
