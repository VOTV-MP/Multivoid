// ui/mod_settings/mod_settings_place.cpp -- see mod_settings_place.h.

#include "mod_settings_place.h"

#include "coop/dev/data_place_red.h"  // [dev] the data place drill's stale row

#include "coop/mod_data/data_place.h"
#include "coop/mod_data/place_move.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"
#include "ui/data_place_window.h"
#include "ui/native_screen.h"

#include <string>

namespace ui::mod_settings::place {
namespace {

namespace DP = coop::data_place;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;

// The value stands against the button's left edge: the button is 150 wide, right-aligned in the row's canvas.
constexpr float kValueRightPx = 150.f + 12.f;
// How much of a folder the value shows, and how much of it after "at the next start:".
constexpr size_t kValueChars = 36;
constexpr size_t kPendingChars = 28;
constexpr uint8_t kHitTestInvisible = 3;   // ESlateVisibility

struct Value {
    size_t                  row = 0;
    ue_wrap::CachedObjRef   text;
};
Value g_values[2];

std::wstring W(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// A sentence with one folder in it.
std::wstring Said(const char* format, const std::wstring& folder) {
    return W(l10n::With(format, coop::text::ToUtf8Exact(folder)).c_str());
}

// A folder cut in the middle: its drive and its last part stay.
std::wstring Cut(const std::wstring& folder, size_t most) {
    if (folder.size() <= most) return folder;
    const size_t sep = folder.find_last_of(L'\\');
    if (sep == std::wstring::npos || sep < 3) return folder.substr(0, most - 3) + L"...";
    const std::wstring head = folder.substr(0, 3) + L"...";
    std::wstring tail = folder.substr(sep);
    if (head.size() + tail.size() > most && most > head.size() + 3) tail = tail.substr(0, most - head.size() - 3) + L"...";
    return head + tail;
}

std::wstring Shown(const std::wstring& folder, size_t most) {
    return DP::IsModFolder(folder) ? W(l10n::T("mod folder")) : Cut(folder, most);
}

// The value of a row and what follows its description: `now` the folder in force, `ordered` the one for a later start.
void Read(const std::wstring& now, const std::optional<std::wstring>& ordered, std::wstring& value, std::wstring& about) {
    if (ordered) {
        value = Said(l10n::T("at the next start: %s"), Shown(*ordered, kPendingChars));
    } else {
        value = now.empty() ? W(l10n::T("not available")) : Shown(now, kValueChars);
    }
    if (!now.empty()) about += L"\n\n" + Said(l10n::T("Now: %s"), now);
    if (ordered) about += L"\n\n" + Said(l10n::T("At the next start: %s"), *ordered);
}

}  // namespace

bool PersonalRead(std::wstring& value, std::wstring& about) {
    const DP::State& state = DP::Now();
    const bool stale = coop::dev::data_place_red::Is(coop::dev::data_place_red::Arm::StaleValue);
    const DP::Ordered ordered = stale ? DP::Ordered{} : DP::Pending();
    Read(state.personal, ordered.personal, value, about);
    if (state.personal.empty() && !state.folder.empty())
        about += L"\n\n" + Said(l10n::T("The folder with your files is not available now: %s"), state.folder);
    if (!state.left.empty()) about += L"\n\n" + Said(l10n::T("Moved at this start from %s"), state.left);
    // Said of the change this start found waiting, not of one ordered since.
    if (ordered.personal && !state.personal.empty() && *ordered.personal == state.waitsFor)
        about += L"\n\n" + W(coop::place_move::DriveThere(*ordered.personal)
                                 ? l10n::T("The change waits: another copy of the game is open.")
                                 : l10n::T("The change waits: the drive of the new folder is not connected."));
    if (!ordered.personal && !state.personal.empty() && DP::IsModFolder(state.personal))
        about += L"\n\n" + W(l10n::T("An update through a mod manager may delete these files. To keep them, choose another "
                                     "folder."));
    return true;
}

bool DownloadedRead(std::wstring& value, std::wstring& about) {
    Read(DP::Now().downloaded, DP::Pending().downloaded, value, about);
    return true;
}

void ChangePersonal() { ui::data_place_window::Open(DP::Group::Personal); }

void ChangeDownloaded() { ui::data_place_window::Open(DP::Group::Downloaded); }

void* MakeValue(void* row) {
    void* const text = NS::Spawn(L"TextBlock", row);
    return text && U::StyleTextBlock(text, 14, NS::Accent(), NS::kJustRight, U::FontFace::Ui) ? text : nullptr;
}

bool AttachValue(size_t index, void* row, void* text) {
    Value& slotOf = g_values[g_values[0].text.Get() && g_values[0].row != index ? 1 : 0];
    void* const canvas = NS::DonorChild(row, L"canvas_v_res");
    if (!canvas || !E::SetWidgetVisibility(text, kHitTestInvisible)) return false;
    void* const slot = U::AddChild(canvas, text);
    const float anchors[4] = {1.f, 0.5f, 1.f, 0.5f};
    const float alignment[2] = {1.f, 0.5f};
    const float position[2] = {-kValueRightPx, 0.f};
    const bool autoSize = true;
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAlignment", alignment, sizeof(alignment)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetPosition", position, sizeof(position)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize)))
        return false;
    slotOf.row = index;
    slotOf.text.Set(text);
    return true;
}

void* ValueOf(size_t index) {
    for (const Value& v : g_values)
        if (v.row == index)
            if (void* const text = v.text.Get()) return text;
    return nullptr;
}

}  // namespace ui::mod_settings::place
