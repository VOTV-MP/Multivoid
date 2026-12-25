// ui/chat/chat_editor.cpp -- see ui/chat/chat_editor.h. The dialogs' frame (ui/native_window_frame) on ui/native_surface
// as a modal: the table of rows, the words and the preview, then Cancel and Done. Nothing is polled: a button's click and a
// field's change event drive it. The question before an own table is replaced is the dialog kit's, which waits behind a
// shown modal, so the window comes down for it and Back builds it again.

#include "ui/chat/chat_editor.h"

#include "chat_editor_detail.h"

#include "coop/comms/chat_words.h"

#include "l10n/l10n.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <cstdint>
#include <utility>

namespace ui::chat_editor {
namespace {

namespace CC = coop::chat_channels;
namespace ND = ui::native_dialog;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr const char* kTag = "chat_editor";
constexpr const char* kAskTag = "chat_editor_replace";

constexpr int   kWindowW = 980;
constexpr int   kZOrder = 1000;       // beside the other windows of ours
constexpr float kNoteGapPx = 8.f;     // above the grey line

// ---- state (game thread) ----

SF::Handle            g_surface;
bool                  g_open = false;
bool                  g_asking = false;    // the question stands in the window's place
ue_wrap::CachedObjRef g_root;
void*                 g_cancel = nullptr;
void*                 g_done = nullptr;
Start                 g_edit;              // what the window was opened with; its table is the draft
uint32_t              g_shownMs = 0;       // GetTickCount() right after the surface showed the window
bool                  g_checkOff = false;  // [dev] the drill's red

void OnClicked(void* widget, void*);

// Each typed name as it is kept; a preset's word stays a word.
CC::Table Cleaned() {
    CC::Table table = g_edit.table;
    for (CC::Channel& row : table.rows)
        if (row.word == CC::Word::None) row.name = detail::CleanName(row.name);
    return table;
}

// What keeps Done off: what the check refuses, then a typed name alike with a preset row's word as this host's screen
// shows it. The check itself compares words in English, as every peer's machine must judge a table alike.
CC::Refusal Faults(const CC::Table& table) {
    const CC::Refusal refusal = CC::Check(table);
    if (!refusal.ok()) return refusal;
    for (size_t i = 0; i < table.rows.size(); ++i) {
        if (table.rows[i].word != CC::Word::None) continue;
        for (const CC::Channel& row : table.rows) {
            if (row.word == CC::Word::None) continue;
            CC::Channel shown;
            shown.name = coop::chat_words::Name(row);
            if (CC::Alike(table.rows[i], shown)) return {static_cast<int>(i) + 1, CC::Why::NameTwice};
        }
    }
    return {};
}

// The draft changed: the words, the preview and Done follow it, judged as Done would hand it over, so a space being typed
// at a name's end is no fault.
void Changed() {
    if (!g_open) return;
    const CC::Table table = Cleaned();
    const CC::Refusal refusal = Faults(table);
    detail::PaintWords(table, refusal);
    WF::SetButtonEnabled(g_done, refusal.ok() || g_checkOff);
}

// What every way down shares; safe when the widgets are gone. The edit stays.
void Forget() {
    if (g_cancel) WC::Unbind(g_cancel);
    if (g_done) WC::Unbind(g_done);
    detail::ForgetRows();
    detail::ForgetWords();
    g_cancel = g_done = nullptr;
    g_root.Reset();
    g_open = false;
}

void TakeDown() {
    if (!g_open) return;
    if (g_root.Alive()) TF::LeaveFocused();
    const SF::Handle surface = g_surface;
    g_surface = SF::Handle{};
    Forget();
    SF::Hide(surface);
}

// A level travel or the menu going took the surface, and our widgets with it.
void OnReleased() {
    g_surface = SF::Handle{};
    Forget();
    g_edit = Start{};
    UE_LOGI("%s: closed (the game took its surface)", kTag);
}

// Escape in a field only leaves it: its text stays. With no field holding the keyboard it is Cancel. Enter answers nothing.
void OnKey(SF::Key key) {
    if (!g_open || key != SF::Key::Back) return;
    if (!detail::LeaveFields()) Close("escape");
}

void* Build() {
    WF::Spec spec;
    spec.title = l10n::T("Chat channels");
    spec.width = kWindowW;
    spec.tag = kTag;
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* const column = NS::Spawn(L"VerticalBox", frame.column);
    if (!column) return nullptr;
    NS::SetSlotPadding(NS::AddVFill(frame.column, column, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding,
                       WF::kBodyMarginPx, 0.f, WF::kBodyMarginPx, WF::kEndPx);
    WF::Passive(column);
    detail::RowHost host;
    host.draft = &g_edit.table;
    host.clicked = &OnClicked;
    host.changed = &Changed;
    if (!detail::BuildRows(column, frame, host) || !detail::BuildWords(column) ||
        !WF::AddTextLine(column, l10n::T("Players get this when you press Apply in Settings."), NS::Dim(), 0.f, kNoteGapPx))
        return nullptr;
    g_cancel = WF::AddButton(frame, l10n::Tc("button", "Cancel"), WF::kButtonGapPx);
    g_done = WF::AddButton(frame, l10n::Tc("button", "Done"), 0.f);
    if (!g_cancel || !g_done || !WC::BindClicked(g_cancel, &OnClicked) || !WC::BindClicked(g_done, &OnClicked))
        return nullptr;
    return frame.root;
}

// The window for the edit held.
void Show() {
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
    g_shownMs = static_cast<uint32_t>(::GetTickCount());
    g_open = true;
    detail::PaintRows();
    Changed();
    UE_LOGI("%s: open (%zu channel(s))", kTag, g_edit.table.rows.size());
}

void Replace() {
    if (!g_asking) return;
    g_asking = false;
    const Start edit = std::move(g_edit);
    g_edit = Start{};
    UE_LOGI("%s: closed (done, the own channels replaced)", kTag);
    if (edit.done) edit.done(edit.table);
}

void BackToTheWindow() {
    if (!g_asking) return;
    g_asking = false;
    Show();
}

// The window is down and the edit kept while the question stands.
void Ask() {
    TakeDown();
    g_asking = true;
    ND::Spec spec;
    spec.tag = kAskTag;
    spec.title = l10n::T("Replace your own channels?");
    ND::Button back;
    back.label = l10n::T("Back");
    back.role = ND::Role::Back;
    back.onClick = &BackToTheWindow;
    ND::Button replace;
    replace.label = l10n::Tc("button", "Replace");
    replace.onClick = &Replace;
    spec.buttons.push_back(std::move(back));
    spec.buttons.push_back(std::move(replace));
    spec.enterAnswers = false;   // what it replaces is the host's own work: a press of its button says so
    spec.onDropped = [](ND::Dropped) {
        g_asking = false;
        g_edit = Start{};
    };
    ND::Open(std::move(spec));
}

void Done() {
    CC::Table table = Cleaned();
    if (!Faults(table).ok() && !g_checkOff) return;
    if (g_edit.onPreset && g_edit.own && !CC::SameRows(*g_edit.own, table)) {
        g_edit.table = std::move(table);
        Ask();
        return;
    }
    const auto done = g_edit.done;
    Close("done");
    if (done) done(table);
}

// Every button of the window and of its rows.
void OnClicked(void* widget, void*) {
    if (!g_open) return;
    // The second press of a double click on what opened the window must not answer it.
    if (ui::native_keys::LeftClickTooSoon(g_shownMs, static_cast<int32_t>(::GetDoubleClickTime()))) return;
    detail::LeaveFields();
    if (widget == g_cancel) {
        Close("cancel");
    } else if (widget == g_done) {
        Done();
    } else if (detail::ClickRows(widget)) {
        detail::PaintRows();
        Changed();
    }
}

}  // namespace

void Open(const Start& start) {
    if (g_open || g_asking) return;
    g_edit = start;
    Show();
    if (!g_open) g_edit = Start{};
}

void Close(const char* why) {
    if (!g_open && !g_asking) return;
    TakeDown();
    if (g_asking) {
        g_asking = false;
        ND::Close(kAskTag);
    }
    g_edit = Start{};
    UE_LOGI("%s: closed (%s)", kTag, why);
}

bool DevRead(DevParts& out) {
    out = DevParts{};
    if (!g_open) return false;
    const uint32_t wait = ::GetDoubleClickTime();
    out.done = g_done;
    detail::DevRows(out);
    detail::DevWords(out);
    out.takesClicks = static_cast<uint32_t>(::GetTickCount()) - g_shownMs >= wait && ui::native_keys::MsSinceLeftPress() >= wait;
    return true;
}

void DevCheckOff(bool off) {
    g_checkOff = off;
    Changed();
}

}  // namespace ui::chat_editor
