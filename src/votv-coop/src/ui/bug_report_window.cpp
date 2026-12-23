// ui/bug_report_window.cpp -- see ui/bug_report_window.h. The dialogs' frame (ui/native_window_frame) on
// ui/native_surface as a modal: its Escape and its Back close it, and Enter goes on to the box of several lines that has
// the keyboard. Nothing is polled: the status is redrawn when coop::bug_report announces a change, and the list of files
// arrives from its worker.

#include "ui/bug_report_window.h"

#include "coop/bug_report/report_bundle.h"
#include "coop/bug_report/report_core.h"
#include "coop/dev/report_window_drill.h"   // the drill's red-arm seam
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_dialog.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ui/open_in_windows.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace ui::bug_report_window {
namespace {

namespace BR = coop::bug_report;
namespace E  = ue_wrap::engine;
namespace ND = ui::native_dialog;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "bug_report_window";

constexpr int   kWindowW = 800;
constexpr float kSidePx = 10.f;   // the content's margin at the window's sides
constexpr float kTextW = kWindowW - 2.f * (WF::kFrameInsetPx + kSidePx);
constexpr float kLabelGapPx = 10.f;   // above a field's name
constexpr float kHappenedH = 110.f, kExpectedH = 64.f;
// The fields' caps in code points. A code point is four bytes at most, so no typed text is over the form's byte caps.
constexpr int32_t kFieldCap = static_cast<int32_t>(BR::kFieldMaxBytes / 4);
constexpr int32_t kContactCap = static_cast<int32_t>(BR::kContactMaxBytes / 4);

constexpr int kZOrder = 1000;   // beside the other windows of ours
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
Parts                 g_parts;
ue_wrap::CachedObjRef g_root;
TF::Field*            g_happened = nullptr;
TF::Field*            g_expected = nullptr;
TF::Field*            g_contact = nullptr;

// What outlives the window: the typed texts, and whether a report this window asked for is still being made.
std::string g_textHappened, g_textExpected, g_textContact;
bool        g_asked = false;
std::string g_error;   // the status line's error, a msgid; empty for none

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

unsigned long long Kb(uint64_t bytes) { return (bytes + 1023) / 1024; }

// ---- the texts and the status ----

// Only while the widgets live: a tree the game took away has nothing to read, and each change was saved as it came.
void SaveTexts() {
    if (!g_root.Alive()) return;
    if (g_happened) g_textHappened = TF::Text(g_happened);
    if (g_expected) g_textExpected = TF::Text(g_expected);
    if (g_contact) g_textContact = TF::Text(g_contact);
}

void OnFieldChange(void*) { SaveTexts(); }

void Paint() {
    if (!g_open || !g_root.Alive()) return;
    const bool building = BR::GetStatus().phase == BR::Phase::Building;
    WF::SetButtonEnabled(g_parts.save, !building);
    const char* const text = building         ? l10n::T("Saving the report...")
                             : g_error.empty() ? nullptr
                                               : l10n::T(g_error.c_str());   // marked where coop/bug_report defines it
    if (!text) {
        E::SetWidgetVisibility(g_parts.status, kCollapsed);
        return;
    }
    E::SetWidgetText(g_parts.status, Wide(text).c_str());
    E::SetTextBlockColorDispatch(g_parts.status, building ? NS::Text() : NS::Bad());
    E::SetWidgetVisibility(g_parts.status, kSelfHitTestInvisible);
}

// The files the bundle would hold as one line, then the entries it makes itself.
std::string FilesLine(const std::vector<BR::Entry>& entries) {
    std::string out;
    const auto add = [&out](const char* item) {
        if (!out.empty()) out += l10n::Tc("list separator", ", ");
        out += item;
    };
    char line[256];
    for (const BR::Entry& e : entries) {
        int n = 0;
        if (!e.leftOut.empty())
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s -- left out: %2$s"), e.name, l10n::T(e.leftOut.c_str()));
        else if (e.tailOnly && e.bytesOnDisk > BR::kUe4ssTailBytes)
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s (last %2$llu KB of %3$llu KB)"), e.name,
                          Kb(BR::kUe4ssTailBytes), Kb(e.bytesOnDisk));
        else
            n = l10n::Fmt(line, sizeof(line), l10n::T("%1$s (%2$llu KB)"), e.name, Kb(e.bytesOnDisk));
        if (n >= 0) add(line);
    }
    for (const char* name : BR::kMadeEntries) {
        if (std::strcmp(name, "multivoid.ini") != 0) add(name);
        else if (l10n::Fmt(line, sizeof(line), l10n::T("%s (without passwords)"), name) >= 0) add(line);
    }
    return out;
}

void OnEntries(const std::vector<BR::Entry>& entries) {
    if (!g_open || !g_root.Alive()) return;
    E::SetWidgetText(g_parts.files, Wide(FilesLine(entries)).c_str());
}

// The report is on disk: said in a dialog of its own, whether or not the window is still up.
void SayDone(const BR::Status& st) {
    const std::wstring path = st.zipPath;
    const std::string name = coop::text::ToUtf8(std::filesystem::path(path).filename().wstring());
    char saved[256];
    if (l10n::Fmt(saved, sizeof(saved), l10n::T("%1$s (%2$llu KB)"), name.c_str(), Kb(st.zipBytes)) < 0) saved[0] = 0;
    ND::Spec spec;
    spec.tag = "report_saved";
    spec.title = l10n::T("Report saved");
    spec.body.push_back({saved, ND::Tone::Body});
    spec.body.push_back({l10n::T("Attach it to your issue on GitHub."), ND::Tone::Detail});
    ND::Button show;
    show.label = l10n::T("Show in folder");
    show.role = ND::Role::Aside;
    show.onClick = [path] { ui::open_in_windows::ShowInFolder(path); };
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    spec.buttons.push_back(std::move(show));
    spec.buttons.push_back(std::move(ok));
    ND::Open(std::move(spec));
}

// Each status change. Only a report this window asked for is said: a drill's own is not.
void OnStatus() {
    const BR::Status st = BR::GetStatus();
    if (g_asked && st.phase == BR::Phase::Done) {
        g_asked = false;
        Close("report saved");
        SayDone(st);
        return;
    }
    if (g_asked && st.phase == BR::Phase::Failed) {
        g_asked = false;
        if (g_open) g_error = st.error;   // closed meanwhile: the log has it
    }
    Paint();
}

// ---- the buttons and the keys ----

void Save() {
    SaveTexts();
    BR::Form form{g_textHappened, g_textExpected, g_textContact};
    if (const char* why = BR::ValidateForm(form)) {
        g_error = why;
        Paint();
        return;
    }
    g_error.clear();
    if (BR::Request(std::move(form))) g_asked = true;
    Paint();
}

void OnClicked(void* button, void*) {
    if (!g_open) return;
    if (button == g_parts.back) Close("back");
    else if (button == g_parts.save) Save();
}

// Enter writes a new line while a box of several lines holds the keyboard. Any other Enter is taken and does nothing, so it
// never presses what stands under the window. The report_window_drill's red arms take every Enter or let every one through.
// The question comes from the window procedure, outside any dispatch: without the hold its engine call would first run the
// posted tasks, one of which may put another dialog up, and this Enter would answer that one.
bool EnterPasses() {
    const ue_wrap::game_thread::DrainHold hold;
    namespace RWD = coop::dev::report_window_drill;
    if (RWD::Disabled(RWD::Fix::EnterPasses)) return false;
    if (RWD::Disabled(RWD::Fix::EnterOnlyToBoxes)) return true;
    return g_open && g_root.Alive() && (TF::Focused(g_happened) || TF::Focused(g_expected));
}

// Escape in a box only ends the typing: the box is blurred and its text stays. With no box holding the keyboard it is Back.
void OnKey(SF::Key key) {
    if (!g_open || key != SF::Key::Back) return;
    const bool typing = TF::Focused(g_happened) || TF::Focused(g_expected) || TF::Focused(g_contact);
    TF::Blur(g_happened);
    TF::Blur(g_expected);
    TF::Blur(g_contact);
    // The report_window_drill's red arm closes without asking whether a box held the keyboard.
    namespace RWD = coop::dev::report_window_drill;
    if (!typing || RWD::Disabled(RWD::Fix::EscapeTaken)) Close("escape");
}

// ---- closing ----

// What every way down shares; safe when the widgets are gone.
void Forget() {
    if (g_parts.back) WC::Unbind(g_parts.back);
    if (g_parts.save) WC::Unbind(g_parts.save);
    TF::Release(g_happened);
    TF::Release(g_expected);
    TF::Release(g_contact);
    g_happened = g_expected = g_contact = nullptr;
    g_parts = Parts{};
    g_root.Reset();
    g_error.clear();
    g_open = false;
}

// A level travel or the menu going took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
}

// ---- the build ----

void Pad(void* widget, float above) {
    NS::SetSlotPadding(NS::SlotOf(widget), P::off::UVerticalBoxSlot_Padding, kSidePx, above, kSidePx, 0.f);
}

void* Line(void* column, const std::string& utf8, const ue_wrap::FLinearColor& colour, float above) {
    void* const text = NS::AddText(column, Wide(utf8).c_str(), WF::kBodyPx, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    WF::Inert(text);
    U::SetAutoWrapText(text, true);
    Pad(text, above);
    return text;
}

// A field's name over the field; `height` 0 is a box of one line.
TF::Field* Named(void* column, const char* name, int32_t cap, float height) {
    if (!Line(column, name, NS::Text(), kLabelGapPx)) return nullptr;
    TF::Field* const field = height > 0.f
                                 ? TF::CreateMultiLine(column, L"", cap, kTextW, height)
                                 : TF::Create(column, L"", cap, kTextW, false, nullptr, /*selectAllOnFocus=*/false);
    if (field) Pad(TF::Box(field), 0.f);
    return field;
}

void* Build() {
    WF::Spec spec;
    spec.title = l10n::T("Report a bug");
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(column), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, WF::kEndPx);
    WF::Passive(column);

    if (!Line(column, l10n::T("Saves a report file on this PC. Nothing is sent."), NS::Text(), 6.f) ||
        !Line(column,
              l10n::T("Multivoid replaces other players' names, addresses and written text in its own log. "
                      "UE4SS.log comes from other mods too: look through the file before you post it. "
                      "What you type here is kept."),
              NS::Dim(), 0.f))
        return nullptr;
    g_happened = Named(column, l10n::T("What happened"), kFieldCap, kHappenedH);
    g_expected = Named(column, l10n::T("What you expected"), kFieldCap, kExpectedH);
    g_contact = Named(column, l10n::T("Contact (optional, e.g. a Discord name)"), kContactCap, 0.f);
    if (!g_happened || !g_expected || !g_contact) return nullptr;
    if (!Line(column, l10n::T("Files that will be included"), NS::Text(), kLabelGapPx)) return nullptr;
    g_parts.files = Line(column, std::string(), NS::Dim(), 0.f);
    g_parts.status = Line(column, std::string(), NS::Text(), kLabelGapPx);
    if (!g_parts.files || !g_parts.status) return nullptr;
    E::SetWidgetVisibility(g_parts.status, kCollapsed);
    g_parts.happened = TF::Box(g_happened);
    g_parts.expected = TF::Box(g_expected);
    g_parts.contact = TF::Box(g_contact);

    g_parts.back = WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx);
    g_parts.save = WF::AddButton(frame, l10n::T("Save report"), 0.f);
    if (!g_parts.back || !g_parts.save || !WC::BindClicked(g_parts.back, &OnClicked) ||
        !WC::BindClicked(g_parts.save, &OnClicked))
        return nullptr;
    return frame.root;
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    BR::OnStatusChanged(&OnStatus);
}

void Open(const std::string& prefill) {
    if (g_open) return;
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
    callbacks.enterPasses = &EnterPasses;
    g_surface = SF::Show(root, kZOrder, SF::Input::Modal, callbacks);
    if (!SF::IsShown(g_surface)) {
        UE_LOGW("%s: the window could not be shown", kTag);
        SF::Hide(g_surface);
        g_surface = SF::Handle{};
        Forget();
        return;
    }
    g_open = true;
    if (g_textHappened.empty()) g_textHappened = prefill;
    TF::SetText(g_happened, g_textHappened);
    TF::SetText(g_expected, g_textExpected);
    TF::SetText(g_contact, g_textContact);
    for (TF::Field* f : {g_happened, g_expected, g_contact}) TF::SetOnChange(f, &OnFieldChange, nullptr);
    Paint();
    BR::RequestEntries(&OnEntries);
    UE_LOGI("%s: open", kTag);
}

void Close(const char* why) {
    if (!g_open) return;
    SaveTexts();
    TF::Blur(g_happened);
    TF::Blur(g_expected);
    TF::Blur(g_contact);
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
    UE_LOGI("%s: closed (%s)", kTag, why);
}

const Parts* DevParts() { return g_open && g_root.Alive() ? &g_parts : nullptr; }

}  // namespace ui::bug_report_window
