// coop/dev/data_place_drill_press.cpp -- see coop/dev/data_place_drill_detail.h.

#include "data_place_drill_detail.h"

#include "drill_turns.h"  // the verdict (src-local)

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstdint>
#include <optional>

namespace coop::dev::data_place_drill::detail {
namespace {

namespace CALLS = ui::mod_settings::calls;
namespace DW    = ui::data_place_window;
namespace MS    = ui::mod_settings;
namespace TU    = coop::dev::drill_turns;
namespace R     = ue_wrap::reflection;
namespace U     = ue_wrap::umg;

constexpr int   kFolderField = 1152;      // the text field of Windows' folder window
constexpr DWORD kBrowseStandMs = 6000;    // that window stands this long for a photograph

void* PartOf(Part part) {
    const DW::Parts* const parts = DW::DevParts();
    return parts ? parts->*part : nullptr;
}

}  // namespace

bool Check(const std::function<std::string()>& fault) {
    std::string why;
    if (!SK::OnGame([&] { why = fault(); })) return false;
    if (why.empty()) return !TU::Over();
    TU::Fail("%hs", why.c_str());
    return false;
}

bool OpenSettings() {
    bool sent = false;
    SK::OnGame([&] { sent = MS::PressSettings(SK::MainMenu()); });
    if (!sent) {
        TU::Invalid("the menu's Settings button could not be pressed");
        return false;
    }
    if (!SK::WaitFor("the folder rows", 60, [] {
            return MS::Built() && MS::PageShown() == MS::Page::Ours && MS::NamedRow(kFiles) && MS::NamedRow(kDownloaded);
        }))
        return false;
    return SK::MenuTicked();
}

bool OpenWindow(const char* ident) {
    bool scrolled = false;
    SK::OnGame([&] { scrolled = U::ScrollWidgetIntoView(MS::Scroll(), MS::NamedRow(ident)); });
    if (!scrolled) {
        TU::Invalid("the row %hs could not be scrolled into view", ident);
        return false;
    }
    if (!SK::MenuTicked() || !SK::PressWidget("Change...", [ident] { return MS::NamedControl(ident); })) return false;
    if (!SK::WaitFor("the folder window", 60, [] { return DW::DevParts() != nullptr; })) return false;
    return SK::MenuTicked();
}

bool PressPart(Part part, const char* what) {
    return SK::PressWidget(what, [part] { return PartOf(part); });
}

bool Type(const std::wstring& text) {
    bool typed = false;
    SK::OnGame([&] {
        void* const sizer = PartOf(&DW::Parts::field);
        void* const edit = sizer ? U::ChildAt(sizer, 0) : nullptr;
        typed = edit && CALLS::SetText(edit, L"EditableTextBox", L"SetText", L"InText", text.c_str());
    });
    if (!typed) {
        TU::Invalid("the window's field could not be written");
        return false;
    }
    return SK::MenuTicked();
}

// Windows' window takes a folder by the text of its one field, which is what a person's click on a folder writes there.
bool Browse(const std::filesystem::path& folder) {
    std::wstring before;
    if (!SK::OnGame([&] { before = LineText(PartOf(&DW::Parts::line)); }) || !PressPart(&DW::Parts::browse, "Browse..."))
        return false;
    HWND window = nullptr, field = nullptr;
    if (!SK::WaitFor("Windows' window for a folder", 60, [&] {
            window = SK::FileWindow();
            field = window ? ::GetDlgItem(window, kFolderField) : nullptr;
            return field && ::GetDlgItem(window, IDOK);
        }))
        return false;
    SK::Shot("dp-browse", kBrowseStandMs);
    ::SendMessageW(field, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(folder.c_str()));
    ::PostMessageW(::GetDlgItem(window, IDOK), BM_CLICK, 0, 0);
    // The answer comes after that window is gone, and the line under the field is what it changes.
    return SK::WaitFor("the answer of Windows' window", 60,
                       [&] { return !SK::FileWindow() && LineText(PartOf(&DW::Parts::line)) != before; });
}

bool WindowGone() {
    return SK::WaitFor("the folder window to close", 60, [] { return DW::DevParts() == nullptr; });
}

std::wstring LineText(void* textBlock) {
    std::wstring text;
    const std::optional<uint8_t> shown = textBlock ? U::WidgetVisibility(textBlock) : std::nullopt;
    if (!shown || *shown == 1 || !CALLS::GetText(textBlock, L"TextBlock", L"GetText", text)) return {};
    return text;
}

std::wstring RowValue(const char* ident) {
    std::wstring value;
    return MS::DevPlaceValue(ident, value) ? value : std::wstring();
}

std::wstring Description(const char* ident) {
    void* const row = MS::NamedRow(ident);
    const int32_t at = row ? R::FindPropertyOffset(R::ClassOf(row), L"description") : -1;
    return at < 0 ? std::wstring()
                  : ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(row) + at);
}

std::wstring Said(const char* format, const std::wstring& folder) {
    return coop::text::FromUtf8Lossy(l10n::With(l10n::T(format), coop::text::ToUtf8Exact(folder)).c_str());
}

bool Order(const std::wstring& typed, const std::wstring& folder) {
    if (!PressPart(&DW::Parts::otherBox, "Another folder") || !Type(typed)) return false;
    if (!Check([&] {
            if (LineText(PartOf(&DW::Parts::line)) != Said("The files will lie in %s", folder))
                return std::string("the window does not say where the files will lie");
            return DW::DevOrderLive() ? std::string() : std::string("a folder that can be chosen and a dead button");
        }))
        return false;
    return PressPart(&DW::Parts::order, "the order button");
}

}  // namespace coop::dev::data_place_drill::detail
