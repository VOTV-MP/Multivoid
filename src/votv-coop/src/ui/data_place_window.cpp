// ui/data_place_window.cpp -- see ui/data_place_window.h. The dialogs' frame (ui/native_window_frame) as a modal on
// ui/native_surface. While the path is typed only its text and its drive's letter are asked; the folder itself is
// asked at Browse, when the keyboard leaves the field and at the order's press, which is also where the write test is
// made. Nothing is polled.

#include "ui/data_place_window.h"

#include "coop/content_policy/offer.h"
#include "coop/mod_data/data_place.h"
#include "coop/mod_data/place_move.h"
#include "coop/mod_data/place_rules.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/data_place_found.h"
#include "ui/file_window.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/widget_click.h"

#include <optional>
#include <string>
#include <vector>

namespace ui::data_place_window {

coop::subscription::SubscriberList<> ordered{"data_place_window::ordered"};

namespace {

namespace DP = coop::data_place;
namespace E  = ue_wrap::engine;
namespace NR = ui::native_screen_rows;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace PR = coop::place_rules;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "data_place_window";

constexpr int     kWindowW = 1060;    // three buttons stand in one row while a change is ordered
constexpr float   kSidePx = 10.f;     // the content's margin at the window's sides
constexpr float   kIndentPx = 47.f;   // what stands under a choice starts where its label does
constexpr float   kFieldW = 830.f, kBrowseW = 150.f, kGapPx = 8.f;
constexpr float   kBlockGapPx = 10.f;
constexpr int32_t kPathCap = 300;
constexpr int     kZOrder = 1000;     // beside the other windows of ours; the dialogs stand above
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;
constexpr wchar_t kSavesWritten[] = L"%LOCALAPPDATA%\\VotV\\Saved\\SaveGames\\multivoid";

enum Choice : int { kMod = 0, kSaves = 1, kOther = 2 };

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
ue_wrap::CachedObjRef g_root;
Parts                 g_parts;
WF::CheckLine         g_checks[3];
TF::Field*            g_field = nullptr;
DP::Group             g_group = DP::Group::Personal;
std::wstring          g_present;   // the folder in force, "" when there is none this time
std::optional<std::wstring> g_ordered;  // the one for a later start
int                   g_choice = kMod;
std::string           g_typed;     // the field's text the target was made of
std::wstring          g_target;    // the folder the choice means, "" for none
PR::Refusal           g_refusal = PR::Refusal::None;
bool                  g_live = false;
std::wstring          g_status;

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }
std::string  U8(const std::wstring& s) { return coop::text::ToUtf8Exact(s); }

bool Same(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() && PR::LowerForm(a) == PR::LowerForm(b);
}

// One whole sentence for each cause a folder is refused for.
const char* Words(PR::Refusal refusal) {
    switch (refusal) {
    case PR::Refusal::NotAPath:      return l10n::T("This is not a folder path. An example: E:\\VotV");
    case PR::Refusal::Network:       return l10n::T("A network path cannot be used. A mapped drive letter can.");
    case PR::Refusal::NoDrive:       return l10n::T("This PC has no drive with that letter.");
    case PR::Refusal::InsideGame:    return l10n::T("This folder is inside the game's folder, which an update or a reinstall rewrites. Choose another.");
    case PR::Refusal::InsideManager: return l10n::T("This folder belongs to the mod manager or to the mod, and an update may delete it. Choose another.");
    case PR::Refusal::TooLong:       return l10n::T("This path is too long. Choose a shorter one.");
    case PR::Refusal::NotWritable:   return l10n::T("The game cannot write to this folder. Choose another.");
    case PR::Refusal::SavesFolder:   return l10n::T("This is the game's saves folder itself, and its backups would copy these files. A folder inside it works.");
    case PR::Refusal::InsideFiles:   return l10n::T("This folder and the present one lie one inside the other. Choose another.");
    case PR::Refusal::None:          break;
    }
    return "";
}

// ---- the choice and what it means ----

// The target and its refusal from the choice and the field. `readMark` asks the typed folder for a folder's mark.
void Retarget(bool readMark) {
    g_typed = TF::Text(g_field);
    g_refusal = PR::Refusal::None;
    if (g_choice == kMod) {
        g_target = DP::ModFolder();
        return;
    }
    if (g_choice == kSaves) {
        g_target = DP::BesideSaves();
        return;
    }
    std::wstring typed = W(g_typed);
    while (!typed.empty() && (typed.back() == L' ' || typed.back() == L'\t')) typed.pop_back();
    while (!typed.empty() && (typed.front() == L' ' || typed.front() == L'\t')) typed.erase(typed.begin());
    g_target = typed.empty() ? std::wstring() : DP::FolderFor(typed, readMark);
    if (g_target.empty() || Same(g_target, DP::ModFolder())) return;
    g_refusal = DP::TypedRefusal(g_target);
    // Only the player's own files are moved, so only they can be moved into themselves.
    if (g_group == DP::Group::Downloaded && g_refusal == PR::Refusal::InsideFiles) g_refusal = PR::Refusal::None;
}

void Line(void* widget, const std::wstring& text, const ue_wrap::FLinearColor& colour) {
    if (text.empty()) {
        E::SetWidgetVisibility(widget, kCollapsed);
        return;
    }
    E::SetWidgetText(widget, text.c_str());
    E::SetTextBlockColorDispatch(widget, colour);
    E::SetWidgetVisibility(widget, kSelfHitTestInvisible);
}

void Paint() {
    if (!g_open || !g_root.Alive()) return;
    for (int i = 0; i < 3; ++i) {
        NR::SetCheck(g_checks[i].image, i == g_choice);
        E::SetTextBlockColorDispatch(g_checks[i].label, i == g_choice ? NS::Value() : NS::Text());
    }
    if (g_choice == kOther && !g_target.empty()) {
        if (g_refusal != PR::Refusal::None) Line(g_parts.line, W(Words(g_refusal)), NS::Bad());
        else Line(g_parts.line, W(l10n::With(l10n::T("The files will lie in %s"), U8(g_target))), NS::Dim());
    } else {
        Line(g_parts.line, {}, NS::Dim());
    }
    Line(g_parts.status, g_status, NS::Bad());
    g_live = !g_target.empty() && g_refusal == PR::Refusal::None && !Same(g_target, g_present) &&
             !(g_ordered && Same(g_target, *g_ordered));
    WF::SetButtonEnabled(g_parts.order, g_live);
}

void Pick(int choice) {
    g_choice = choice;
    g_status.clear();
    Retarget(false);
    Paint();
}

// ---- the order ----

// What an order got: said in the window, or the window closes and the screen behind reads the folders again.
bool Taken(const DP::Answer& answer) { return answer.taken && answer.refusal == PR::Refusal::None; }

void Answered(const DP::Answer& answer) {
    if (Taken(answer)) {
        UE_LOGI("%s: the order was taken", kTag);
        Close("ordered");
        ordered.Call();
        return;
    }
    const bool badRow = g_group == DP::Group::Downloaded && DP::Now().trouble == DP::Trouble::BadRow;   // it rewrites none
    g_status = W(answer.refusal != PR::Refusal::None ? Words(answer.refusal)
                 : badRow ? l10n::T("The file that remembers the folder names a folder that cannot be used.")
                          : l10n::T("Not saved: another copy of the game is changing the folders, or the file cannot be written."));
    UE_LOGW("%s: the order was not taken (refusal %d)", kTag, static_cast<int>(answer.refusal));
    Paint();
}

void Fail(const std::string& words) {
    g_status = W(words);
    UE_LOGI("%s: not ordered: the folder does not serve", kTag);
    Paint();
}

void Order() {
    if (!g_live) return;
    g_status.clear();
    if (g_choice == kOther) {
        // The folder's mark is read now; a target it changes is shown first and ordered by the next press.
        const std::wstring shown = g_target;
        Retarget(true);
        Paint();
        if (!Same(shown, g_target) || !g_live) return;
    }
    const std::wstring target = g_target;
    if (g_group == DP::Group::Downloaded) {
        Answered(DP::ChangeDownloaded(target));
        return;
    }
    const bool mod = Same(target, DP::ModFolder());
    if (mod && g_present.empty()) {
        Answered(DP::ChangePersonal(target, coop::place_record::How::Start));
        return;
    }
    if (!mod) {
        const PR::Refusal refusal = PR::Check(target, PR::Here()).refusal;
        if (refusal != PR::Refusal::None) return Fail(Words(refusal));
    }
    const coop::place_move::Look look = DP::LookAt(target);
    if (!look.ok) return Fail(l10n::T("This folder cannot be read."));
    if (look.files) {
        // One modal shows at a time, so the question takes this window's place; the window comes back with the folder
        // it asked about when the answer is no, or when the order was not taken.
        const bool stays = !g_present.empty();
        Close("asks");
        ui::data_place_found::Open(
            target, stays,
            [target] {
                const DP::Answer answer = DP::ChangePersonal(target, coop::place_record::How::Use);
                if (!Taken(answer)) Open(DP::Group::Personal, target);
                Answered(answer);
            },
            [target] { Open(DP::Group::Personal, target); });
        return;
    }
    if (g_present.empty()) return Fail(l10n::T("There are no Multivoid files in this folder."));
    Answered(DP::ChangePersonal(target, coop::place_record::How::Bring));
}

void CancelOrder() {
    Answered(DP::CancelChange(g_group));
}

// ---- the events ----

void OnFieldChange(void*) {
    if (!g_open || TF::Text(g_field) == g_typed) return;
    g_choice = kOther;
    g_status.clear();
    Retarget(false);
    Paint();
}

void OnFieldLeft(void*) {
    if (!g_open || g_choice != kOther) return;
    Retarget(true);
    Paint();
}

void OnFolder(std::vector<std::wstring> paths) {
    if (!g_open || !g_root.Alive() || paths.empty()) return;
    g_typed = U8(paths.front());
    TF::SetText(g_field, g_typed);
    g_choice = kOther;
    g_status.clear();
    Retarget(true);
    Paint();
}

void OnClicked(void* button, void*) {
    if (!g_open) return;
    if (button == g_parts.modBox) Pick(kMod);
    else if (button == g_parts.savesBox) Pick(kSaves);
    else if (button == g_parts.otherBox) Pick(kOther);
    else if (button == g_parts.browse) ui::file_window::Ask({"", "", "", false, true}, &OnFolder);
    else if (button == g_parts.cancel) Close("back");
    else if (button == g_parts.cancelChange) CancelOrder();
    else if (button == g_parts.order) Order();
}

// Escape in the field only ends the typing; with the keyboard elsewhere it is Back. Enter is no answer.
void OnKey(SF::Key key) {
    if (!g_open || key != SF::Key::Back) return;
    if (TF::Focused(g_field)) TF::Blur(g_field);
    else Close("escape");
}

// ---- closing ----

void Forget() {
    for (void* b : {g_parts.modBox, g_parts.savesBox, g_parts.otherBox, g_parts.browse, g_parts.cancel,
                    g_parts.cancelChange, g_parts.order})
        if (b) WC::Unbind(b);
    TF::Release(g_field);
    g_field = nullptr;
    g_parts = Parts{};
    for (WF::CheckLine& c : g_checks) c = WF::CheckLine{};
    g_root.Reset();
    g_live = false;
    g_open = false;
}

void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
}

// ---- the build ----

void Pad(void* widget, float left, float above) {
    NS::SetSlotPadding(NS::SlotOf(widget), P::off::UVerticalBoxSlot_Padding, left, above, kSidePx, 0.f);
}

void* Text(void* column, const std::string& utf8, const ue_wrap::FLinearColor& colour, float left, float above) {
    void* const text = WF::AddTextLine(column, utf8, colour, kSidePx, above);
    if (text) Pad(text, left, above);
    return text;
}

bool Choose(void* column, int which, const char* label, float above) {
    return WF::AddCheckLine(column, label, std::string(), false, WF::WrapWidth(kWindowW), above, 0.f, g_checks[which]);
}

// The line under the choices about what an order will do with the files there are now.
std::string Foot() {
    if (g_group == DP::Group::Downloaded)
        return l10n::T("Downloaded files are not copied: they are downloaded again when needed.");
    if (g_present.empty())
        return l10n::T("Only a folder that already has your files can be chosen. The mod folder starts empty.");
    const coop::place_move::Look look = DP::LookAt(g_present);
    if (look.count == 0) return l10n::T("The new folder is used from the next start of the game.");
    char files[96], line[1024];
    if (l10n::Fmt(files, sizeof(files), l10n::Tn("%llu file", "%llu files", look.count),
                  static_cast<unsigned long long>(look.count)) < 0)
        return {};
    const std::string size = coop::content_policy::offer::BytesText(look.bytes);
    return l10n::Fmt(line, sizeof(line),
                     l10n::T("Files are copied at the next start of the game: %1$s, %2$s. The old ones stay in %3$s, in a folder named moved- and the date."),
                     files, size.c_str(), U8(g_present).c_str()) >= 0
               ? line
               : "";
}

void* Build() {
    WF::Spec spec;
    spec.title = g_group == DP::Group::Personal ? l10n::T("Where to keep your files")
                                                : l10n::T("Where to keep downloaded files");
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(column), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, WF::kEndPx);
    WF::Passive(column);

    if (!Choose(column, kMod, l10n::T("Mod folder"), 6.f)) return nullptr;
    if (g_group == DP::Group::Personal &&
        !Text(column, l10n::T("An update through a mod manager may delete these files."), NS::Dim(), kIndentPx, 0.f))
        return nullptr;
    if (!Choose(column, kSaves, l10n::T("Beside the game's saves"), kBlockGapPx) ||
        !Text(column, U8(kSavesWritten), NS::Dim(), kIndentPx, 0.f) ||
        !Text(column, l10n::T("A mod update does not touch them."), NS::Dim(), kIndentPx, 0.f) ||
        !Choose(column, kOther, l10n::T("Another folder"), kBlockGapPx) ||
        !Text(column, l10n::T("Type a path or press Browse. Any drive of this PC will do, but not the game's folder."), NS::Dim(),
              kIndentPx, 0.f))
        return nullptr;

    void* const row = NS::Spawn(L"HorizontalBox", column);
    if (!row) return nullptr;
    NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop);
    Pad(row, kIndentPx, 4.f);
    g_field = TF::Create(row, L"", kPathCap, kFieldW, false, nullptr, /*selectAllOnFocus=*/false);
    if (!g_field) return nullptr;
    NR::Row browse;
    browse.controls = row;
    g_parts.browse = NR::BuildValueButton(browse, W(l10n::T("Browse...")).c_str(), kBrowseW);
    if (!g_parts.browse) return nullptr;
    g_parts.line = Text(column, std::string(), NS::Dim(), kIndentPx, 2.f);
    g_parts.foot = Text(column, Foot(), NS::Text(), kSidePx, kBlockGapPx);
    g_parts.status = Text(column, std::string(), NS::Bad(), kSidePx, kBlockGapPx);
    if (!g_parts.line || !g_parts.foot || !g_parts.status) return nullptr;

    g_parts.cancel = WF::AddButton(frame, l10n::Tc("button", "Cancel"), WF::kButtonGapPx);
    if (g_ordered) g_parts.cancelChange = WF::AddButton(frame, l10n::T("Cancel the change"), WF::kButtonGapPx);
    g_parts.order = WF::AddButton(frame,
                                  g_group == DP::Group::Personal && g_present.empty() ? l10n::T("Use at the next start")
                                                                                      : l10n::T("Move at the next start"),
                                  0.f);
    if (!g_parts.cancel || !g_parts.order || (g_ordered && !g_parts.cancelChange)) return nullptr;
    g_parts.modBox = g_checks[kMod].button;
    g_parts.savesBox = g_checks[kSaves].button;
    g_parts.otherBox = g_checks[kOther].button;
    g_parts.field = TF::Box(g_field);
    for (void* b : {g_parts.modBox, g_parts.savesBox, g_parts.otherBox, g_parts.browse, g_parts.cancel, g_parts.order})
        if (!WC::BindClicked(b, &OnClicked)) return nullptr;
    if (g_parts.cancelChange && !WC::BindClicked(g_parts.cancelChange, &OnClicked)) return nullptr;
    return frame.root;
}

}  // namespace

void Open(DP::Group group, const std::wstring& suggest) {
    if (g_open) return;
    const DP::State& state = DP::Now();
    const DP::Ordered pending = DP::Pending();
    const bool personal = group == DP::Group::Personal;
    g_group = group;
    g_present = personal ? state.personal : state.downloaded;
    g_ordered = personal ? pending.personal : pending.downloaded;
    g_status.clear();

    void* const root = Build();
    if (!root) {
        UE_LOGE("%s: the window did not build", kTag);
        Forget();
        return;
    }
    g_root.Set(root);
    SF::Callbacks callbacks;
    callbacks.onKey = &OnKey;
    callbacks.onReleased = &OnReleased;
    g_surface = SF::Show(root, kZOrder, SF::Input::Modal, callbacks);
    if (!SF::IsShown(g_surface)) {
        UE_LOGW("%s: the window could not be shown", kTag);
        SF::Hide(g_surface);
        g_surface = SF::Handle{};
        Forget();
        return;
    }
    g_open = true;
    // The choice that stands: what is ordered, else what is in force.
    const std::wstring current = !suggest.empty() ? suggest : (g_ordered ? *g_ordered : g_present);
    if (Same(current, DP::ModFolder())) g_choice = kMod;
    else if (Same(current, DP::BesideSaves())) g_choice = kSaves;
    else g_choice = kOther;
    g_typed = g_choice == kOther ? U8(current) : std::string();
    TF::SetText(g_field, g_typed);
    TF::SetOnChange(g_field, &OnFieldChange, nullptr);
    TF::SetOnFocusMoved(g_field, &OnFieldLeft, nullptr);
    Retarget(true);
    Paint();
    UE_LOGI("%s: open for the %s", kTag, personal ? "player's files" : "downloads");
}

void Close(const char* why) {
    if (!g_open) return;
    TF::Blur(g_field);
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
    UE_LOGI("%s: closed (%s)", kTag, why);
}

const Parts* DevParts() { return g_open && g_root.Alive() ? &g_parts : nullptr; }

bool DevOrderLive() { return g_open && g_live; }

}  // namespace ui::data_place_window
