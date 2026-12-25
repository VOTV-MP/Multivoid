// ui/chat/chat_bar.cpp -- see ui/chat/chat_bar.h.
//
// The box keeps the line's text, this file keeps a copy of it to know what an edit changed. The engine does not say where
// the caret is: after an edit it is where the old and the new text stop differing; after a write of ours, which the focused
// box answers by moving the caret to the end, it is the end; after an arrow, Home, End or a press on the field it is
// unknown, and the suggestions hide until the next edit.

#include "ui/chat/chat_bar.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_resolve.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/comms/chat_words.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/chat_drill_native.h"
#include "coop/input/input_owner.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/chat/chat_bar_label.h"
#include "ui/chat/chat_emoji_grid.h"
#include "ui/chat/chat_lines.h"
#include "ui/chat/chat_suggest.h"
#include "ui/chat/chat_tab_strip.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_text_field.h"
#include "ui/pause_menu_state.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <string>

namespace ui::chat_bar {
namespace {

namespace NS = ui::native_screen;
namespace SF = ui::native_surface;
namespace TF = ui::native_text_field;
namespace CS = ui::chat_suggest;
namespace EG = ui::chat_emoji_grid;
namespace LB = ui::chat_bar_label;
namespace ST = ui::chat_tab_strip;
namespace RS = coop::chat_resolve;
namespace CT = coop::chat_table;
namespace CW = coop::chat_words;
namespace TB = coop::chat_tabs;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace CE = ue_wrap::chat_emoji;
namespace GT = ue_wrap::game_thread;
namespace drill = coop::dev::chat_drill_native;

constexpr int kZOrder = 1000;
constexpr size_t kMaxBytes = sizeof(DrillView::line) - 1;   // what the wire's chat payload carries
static_assert(kMaxBytes == 203);
constexpr size_t kHistoryMax = 16;
constexpr float kLeftPx = 14.f;       // to the screen's left edge
constexpr float kBelowPx = 6.f;       // under the lines' bottom edge, which is half way down the screen
constexpr float kButtonPx = 34.f;     // the emoji button, square
constexpr float kButtonEmojiPx = 20.f;   // the emoji on it
constexpr float kPanelGapPx = 4.f;    // between the field and the panels under it
constexpr float kBaseTextPx = 14.f;
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3, kSelfHitTestInvisible = 4, kVisible = 0;

struct Bar {
    bool built = false;
    SF::Handle surface;
    void* tree = nullptr;
    void* panels = nullptr;       // the suggestions and the grid
    void* button = nullptr;       // the emoji button
    void* mark = nullptr;         // the emoji on it
    TF::Field* field = nullptr;
    float textPx = 0.f;
    bool buttonShown = false;
    bool shortHint = false;       // the field's hint is the one that fits beside a label
    std::shared_ptr<const coop::chat_channels::Table> table;   // the one the label was made from
    uint32_t revision = 0;        // chat_table's, when `table` was taken
    uint16_t tab = 0;             // the open tab the label was made for
    bool unconfirmed = false;     // a new table sends the line elsewhere: the next Enter only says so
};

std::atomic<bool> g_open{false};
Bar g_bar;                            // game thread, as all below
std::string g_text;                   // the line as the field holds it
std::optional<size_t> g_caret;        // bytes; nullopt while unknown
std::deque<std::string> g_history;    // the sent lines, newest last
int g_historyAt = -1;                 // -1 while the line is the player's own
std::string g_liveStash;              // that line, while the history is browsed
uint32_t g_leftSeen = 0;              // the left presses counted at the last caret news
unsigned g_tabs = 0;
unsigned g_applied = 0;
unsigned g_releases = 0;

std::wstring W(const char* s) { return coop::text::FromUtf8Lossy(s); }

// A byte inside a UTF-8 character, past its first.
bool Continues(char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }

// Where the caret stands after `from` became `to` by one edit: the end of what `to` does not share with `from`.
size_t CaretAfter(const std::string& from, const std::string& to) {
    const size_t shorter = std::min(from.size(), to.size());
    size_t head = 0;
    while (head < shorter && from[head] == to[head]) ++head;
    size_t tail = 0;
    while (tail < shorter - head && from[from.size() - 1 - tail] == to[to.size() - 1 - tail]) ++tail;
    size_t at = to.size() - tail;
    while (at < to.size() && Continues(to[at])) ++at;
    return at;
}

// `to`, the box's text after one edit of `from`, held to the cap: the excess comes off the end of what the edit put in
// (where CaretAfter stands), in whole characters, so no text that stood before goes. `from` is within the cap.
std::string HeldToCap(const std::string& from, const std::string& to) {
    if (to.size() <= kMaxBytes) return to;
    const size_t end = CaretAfter(from, to);
    size_t begin = end - (to.size() - kMaxBytes);
    while (begin > 0 && Continues(to[begin])) --begin;
    return to.substr(0, begin) + to.substr(end);
}

const char* Hint(bool besideLabel) {
    return besideLabel ? l10n::T("Enter = send") : l10n::T("Enter = send, Esc = close, Up/Down = history");
}

// The label says who would hear the line as it stands, by the table it was made from. A line held for a second look has one
// under every table, or there would be nothing to look at. An emptied line has nothing left to confirm.
void Retarget() {
    if (g_text.empty()) g_bar.unconfirmed = false;
    const RS::Target target = RS::Resolve(*g_bar.table, g_text, g_bar.tab);
    const coop::chat_channels::Channel* const row = CT::Find(*g_bar.table, target.channel);
    const bool shows = row && !target.command && (g_bar.unconfirmed || CW::NeedsLabel(*g_bar.table));
    LB::Say(shows ? row : nullptr, TF::Box(g_bar.field));
    if (shows != g_bar.shortHint) {
        g_bar.shortHint = shows;
        TF::SetHint(g_bar.field, Hint(shows));
    }
    if (!g_bar.unconfirmed) LB::Blink(false);
}

// The words drill's red: a changed table never leaves the bar unconfirmed.
bool ConfirmOff() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_confirm_off);
    return v;
}

// The host's table moved since the label was made. When the line in the bar would now go to another channel, the bar is
// unconfirmed: the label blinks and the next Enter sends nothing.
void FollowTable() {
    if (!g_bar.built) return;
    const uint32_t revision = CT::Revision();
    if (revision == g_bar.revision) return;
    const auto live = CT::Current();
    // The open tab goes on under its successor, so each side is asked with its own.
    const uint16_t tab = TB::Now().Open();
    const RS::Target was = RS::Resolve(*g_bar.table, g_text, g_bar.tab);
    const RS::Target now = RS::Resolve(*live, g_text, tab);
    if (!was.command && g_text.find_first_not_of(' ') != std::string::npos && was.channel != now.channel && !ConfirmOff()) {
        g_bar.unconfirmed = true;
        LB::Blink(true);
    }
    g_bar.revision = revision;
    g_bar.table = live;
    g_bar.tab = tab;
    Retarget();
}

// The player chose another tab, which only changes what the label says.
void ShowTab() {
    g_bar.tab = TB::Now().Open();
    Retarget();
    ST::Sync();
}

void OnTabClicked(uint16_t tab) {
    if (!g_bar.built) return;
    FollowTable();
    TB::SetOpen(tab);
    ShowTab();
    TF::Focus(g_bar.field);
}

// The line written by us, within the cap: the box is focused first, so the caret goes to the end. The model is written
// before the box, whose change event then finds nothing new.
void Write(std::string next) {
    g_text = std::move(next);
    g_caret = g_text.size();
    TF::Focus(g_bar.field);
    TF::SetText(g_bar.field, g_text);
    Retarget();
}

// The suggestions for the text and the caret as they are; the emoji grid gives way to a list, one panel under the bar at a time.
void RefreshList() {
    CS::Refresh(g_text, g_caret);
    if (CS::Up()) EG::Show(false);
}

// A candidate's edit of the line. One that does not fit whole is not made: the cycle stops and the line stays.
void Apply(const CS::Edit& edit) {
    const size_t from = std::min(edit.from, g_text.size());
    const size_t gone = std::min(edit.len, g_text.size() - from);
    std::string next = g_text.substr(0, from) + edit.text + g_text.substr(from + gone);
    if (next.size() > kMaxBytes) {
        CS::StopCycle();
        CS::Refresh(g_text, g_caret);
        return;
    }
    Write(std::move(next));
    g_historyAt = -1;   // the line is the player's own again
    ++g_applied;
    if (!CS::Cycling()) RefreshList();
}

void OnPicked(int index) {
    if (!g_bar.built) return;
    if (const auto edit = CS::Pick(index)) Apply(*edit);
}

// The grid stays for the next one; the button, a list of names and the end of the bar close it.
void OnEmojiPicked(const std::string& name) {
    if (!g_bar.built) return;
    CS::StopCycle();
    Apply(CS::Edit{g_caret.value_or(g_text.size()), 0, ":" + name + ": "});
}

// The button stands once the emoji table is up, which its own emoji comes from.
void ShowButton() {
    if (g_bar.buttonShown || CE::BrushTable() != CE::BrushState::Ready) return;
    g_bar.buttonShown = true;
    if (const void* const smile = CE::BrushFor("smile")) U::SetBrush(g_bar.mark, smile, kButtonEmojiPx);
    E::SetWidgetVisibility(g_bar.button, kVisible);
}

void OnButtonClicked(void* /*button*/, void*) {
    if (!g_bar.built) return;
    if (!EG::Built() && !EG::Build(g_bar.panels, g_bar.tree, g_bar.textPx, &OnEmojiPicked)) {
        UE_LOGW("chat_bar: the emoji grid did not build");
        EG::Forget();
        return;
    }
    EG::Show(!EG::Shown());
    if (EG::Shown() && CS::Up()) CS::Refresh(g_text, std::nullopt);   // one panel under the bar at a time
    TF::Focus(g_bar.field);
}

// Inside the box's own change event: it reads the text and never releases the field.
void OnChange(void*) {
    if (!g_bar.built) return;
    const std::string& raw = TF::Text(g_bar.field);
    if (raw == g_text) return;
    std::string next = HeldToCap(g_text, raw);
    const bool cut = next.size() != raw.size();
    g_caret = cut ? next.size() : CaretAfter(g_text, next);
    g_text = std::move(next);
    if (cut) TF::SetText(g_bar.field, g_text);
    g_historyAt = -1;
    CS::StopCycle();
    Retarget();
    RefreshList();
    ShowButton();
}

void OnFocusMoved(void*) {
    if (IsOpen() && g_bar.built) TF::Focus(g_bar.field);
}

void Submit() {
    FollowTable();
    if (!g_text.empty()) {
        const RS::Target target = RS::Resolve(*g_bar.table, g_text, g_bar.tab);
        if (target.command) {
            coop::command_sync::Submit(g_text.substr(1));
        } else if (g_bar.unconfirmed) {
            g_bar.unconfirmed = false;
            Retarget();
            coop::chat_feed::Push(std::string(CW::LookAgainText()), coop::chat_feed::Keep::Transient);
            return;   // the bar stays open with the line
        } else {
            // A guest without a table of its host's was shown no label, and names no channel.
            const uint16_t channel = coop::chat_sync::PlainChannel() == 0 ? 0 : target.channel;
            coop::chat_sync::QueueSend(channel, std::string(target.text));
        }
        if (g_history.empty() || g_history.back() != g_text) {
            g_history.push_back(g_text);
            if (g_history.size() > kHistoryMax) g_history.pop_front();
        }
    }
    Close();
}

// Up and Down through the sent lines; the line being written is kept and comes back past the newest.
void Recall(int direction) {
    if (g_history.empty()) return;
    const int last = static_cast<int>(g_history.size()) - 1;
    if (direction < 0) {
        if (g_historyAt < 0) {
            g_liveStash = g_text;
            g_historyAt = last;
        } else if (g_historyAt > 0) {
            --g_historyAt;
        }
    } else {
        if (g_historyAt < 0) return;
        g_historyAt = g_historyAt < last ? g_historyAt + 1 : -1;
    }
    Write(g_historyAt < 0 ? g_liveStash : g_history[static_cast<size_t>(g_historyAt)]);
    CS::StopCycle();
    RefreshList();
}

// Up and Down move the list's highlight while it shows one, and keep to the sent lines once one is being browsed.
void Arrow(int direction) {
    if (g_historyAt < 0 && CS::Move(direction)) return;
    Recall(direction);
}

// On an empty line Tab opens the next tab, when there are tabs; else it completes.
void Tab() {
    ++g_tabs;
    if (g_text.empty() && TB::Now().Drawn()) {
        FollowTable();
        TB::Next();
        ShowTab();
        return;
    }
    if (!CS::Cycling()) RefreshList();
    if (const auto edit = CS::Tab()) Apply(*edit);
}

// A left press or a caret key: a press counts only on the field.
void CaretNews() {
    const uint32_t presses = ui::native_keys::LeftPresses();
    const bool pressed = presses != g_leftSeen;
    g_leftSeen = presses;
    bool hovered = false;
    if (void* const edit = U::ChildAt(TF::Box(g_bar.field), 0)) U::WidgetIsHovered(edit, hovered);
    if (pressed && !hovered) return;
    g_caret.reset();
    CS::StopCycle();
    CS::Refresh(g_text, g_caret);
}

void OnKey(SF::Key key) {
    if (!g_bar.built || !IsOpen()) return;   // a key behind the one that closed the bar is nobody's
    ShowButton();
    switch (key) {
        case SF::Key::Back:        Close(); break;
        case SF::Key::Confirm:     Submit(); break;
        case SF::Key::Tab:         Tab(); break;
        case SF::Key::Up:          Arrow(-1); break;
        case SF::Key::Down:        Arrow(1); break;
        case SF::Key::PageUp:      ui::chat_lines::Page(-1); break;
        case SF::Key::PageDown:    ui::chat_lines::Page(1); break;
        case SF::Key::CaretMoved:  CaretNews(); break;
    }
}

// The one teardown: Close's and the surface's own release.
void Teardown() {
    if (!g_bar.built) return;
    coop::chat_feed::SetChatOpen(false);
    TB::SetBarOpen(false);
    coop::input::input_owner::PublishNativeOwnsText(false);
    ui::chat_lines::SetOpen(false);
    TF::Release(g_bar.field);
    CS::Forget();
    EG::Forget();
    LB::Forget();
    ST::Forget();
    if (g_bar.button) WC::Unbind(g_bar.button);
    g_bar = Bar{};
    g_text.clear();
    g_caret.reset();
    g_historyAt = -1;
    g_liveStash.clear();
}

void OnReleased() {
    ++g_releases;
    UE_LOGI("chat_bar: released by the screen");
    g_open.store(false, std::memory_order_relaxed);
    Teardown();
}

// The widgets: a canvas, and on it the field's row with the panels under it, and the tabs over the lines.
bool BuildTree(void*& root) {
    float width = 0.f, openHeight = 0.f;
    if (!ui::chat_lines::Measure(width, openHeight)) return false;
    void* ovl = nullptr;
    if (!NS::SpawnTreeRoot(E::GetWorldContext(), root, ovl)) return false;
    void* const tree = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree);
    void* const canvas = NS::Spawn(L"CanvasPanel", tree);
    void* const col = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const line = NS::Spawn(L"HorizontalBox", tree);
    void* const panels = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const size = NS::Spawn(L"SizeBox", tree);
    void* const button = NS::Spawn(P::name::ButtonClass, tree);
    void* const face = NS::Spawn(L"Overlay", tree);
    void* const back = NS::Spawn(L"Image", tree);
    void* const mark = NS::Spawn(L"Image", tree);
    if (!canvas || !col || !line || !panels || !size || !button || !face || !back || !mark) return false;

    U::AddChild(ovl, canvas);
    U::SetSlotAlign(NS::SlotOf(canvas), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    void* const slot = U::AddChild(canvas, col);
    const float anchors[4] = {0.f, 0.5f, 0.f, 0.5f};
    const float alignment[2] = {0.f, 0.f};
    const float position[2] = {kLeftPx, kBelowPx};
    const bool autoSize = true;
    if (!slot || !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAlignment", alignment, sizeof(alignment)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetPosition", position, sizeof(position)) ||
        !U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAutoSize", &autoSize, sizeof(autoSize)))
        return false;
    if (!ST::Build(canvas, tree, width, kLeftPx, openHeight, &OnTabClicked))
        UE_LOGW("chat_bar: the tab strip did not build -- the tabs open by Tab alone");

    g_bar.tree = tree;
    g_bar.textPx = kBaseTextPx * coop::config::ResolveFloat(::coop::config_registry::rows::ui_chat_size);
    U::AddChild(col, line);
    // The cap is the bar's, in bytes: a cut by the field would take the line's end, not the end of what was put in.
    const float fieldPx = width - kButtonPx - kPanelGapPx;
    if (!LB::Build(line, tree, width, fieldPx, kPanelGapPx, g_bar.textPx)) return false;
    const ue_wrap::FLinearColor white = NS::Text();   // as the lines above it
    g_bar.field = TF::Create(line, W(Hint(false)).c_str(),
                             INT32_MAX, fieldPx, false, &white, false);
    if (!g_bar.field) return false;

    U::SetSizeBoxWidth(size, kButtonPx);
    U::SetSizeBoxHeight(size, kButtonPx);
    U::SetImageTintRaw(back, NS::Srgb(64, 64, 64));
    U::AddChild(face, back);
    U::SetSlotAlign(NS::SlotOf(back), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::AddChild(face, mark);
    U::SetSlotAlign(NS::SlotOf(mark), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
    E::SetWidgetVisibility(face, kHitTestInvisible);
    if (!U::WrapFlat(button, face)) return false;
    U::SetContent(size, button);
    NS::AddHFill(line, size, 0.f, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(size), P::off::UHorizontalBoxSlot_Padding, kPanelGapPx, 0.f, 0.f, 0.f);
    if (!WC::BindClicked(button, &OnButtonClicked)) return false;
    g_bar.button = button;
    g_bar.mark = mark;
    E::SetWidgetToolTip(button, W(l10n::T("Emoji: click one to add it, or type : and a name")).c_str());
    E::SetWidgetVisibility(button, kCollapsed);

    U::AddChild(col, panels);
    NS::SetSlotPadding(NS::SlotOf(panels), P::off::UVerticalBoxSlot_Padding, 0.f, kPanelGapPx, 0.f, 0.f);
    g_bar.panels = panels;
    if (!CS::Build(panels, tree, width, g_bar.textPx, &OnPicked))
        UE_LOGW("chat_bar: the suggestions did not build -- the line is typed without them");
    for (void* w : {ovl, canvas, col, line, panels}) E::SetWidgetVisibility(w, kSelfHitTestInvisible);
    return true;
}

// What a failed opening leaves behind, dropped; the bar is not open.
void Abandon() {
    if (g_bar.field) TF::Release(g_bar.field);
    CS::Forget();
    EG::Forget();
    LB::Forget();
    ST::Forget();
    if (g_bar.button) WC::Unbind(g_bar.button);
    g_bar = Bar{};
    g_open.store(false, std::memory_order_relaxed);
}

void DoOpen() {
    if (!IsOpen() || g_bar.built) return;
    void* root = nullptr;
    if (!BuildTree(root)) {
        UE_LOGW("chat_bar: the bar did not build");
        Abandon();
        return;
    }
    // The three switches here are the chat drill's red arms; all are off outside it.
    g_bar.surface = SF::Show(root, kZOrder, SF::Input::Modal,
                             {&OnKey, &OnReleased, !drill::Disabled(drill::Fix::NavKeys),
                              !drill::Disabled(drill::Fix::Yields), kSelfHitTestInvisible});
    if (!g_bar.surface.valid() || !SF::IsShown(g_bar.surface)) {
        UE_LOGW("chat_bar: the bar could not be put on the screen");
        const SF::Handle h = g_bar.surface;
        Abandon();
        SF::Hide(h);
        return;
    }
    g_bar.built = true;
    g_bar.revision = CT::Revision();   // before the table, so a change between the two is met at the next tick
    g_bar.table = CT::Current();
    TF::SetOnChange(g_bar.field, &OnChange, nullptr);
    TF::SetOnFocusMoved(g_bar.field, &OnFocusMoved, nullptr);
    g_leftSeen = ui::native_keys::LeftPresses();
    g_text.clear();
    g_caret = 0;
    TB::SetBarOpen(true);
    g_bar.tab = TB::Now().Open();   // the tab the bar was shut on, when it still stands
    Retarget();
    ST::Sync();
    TF::Focus(g_bar.field);
    if (!drill::Disabled(drill::Fix::TtlCall)) coop::chat_feed::SetChatOpen(true);
    coop::input::input_owner::PublishNativeOwnsText(true);
    ui::chat_lines::SetOpen(true);
    (void)coop::command_sync::CompletionSnapshot();   // so the catalog is there by the first `/`
    ShowButton();
}

void DoClose() {
    if (!g_bar.built) return;
    const SF::Handle h = g_bar.surface;
    Teardown();
    SF::Hide(h);
}

}  // namespace

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

void Open() {
    if (g_open.exchange(true, std::memory_order_relaxed)) return;
    GT::Post([] { DoOpen(); });
}

void Close() {
    if (!g_open.exchange(false, std::memory_order_relaxed)) return;
    GT::Post([] { DoClose(); });
}

void Tick() {
    TB::Follow();   // the tabs follow a changed table with the bar shut too
    if (!IsOpen()) return;
    if (ui::pause_menu_state::IsPauseMenuOpen()) {
        Close();
        return;
    }
    FollowTable();
    ST::Sync();
    LB::Tick();
}

DrillView ReadForDrill() {
    DrillView view;
    view.fieldActive = IsOpen() && g_bar.built && TF::Focused(g_bar.field);
    view.tabsHandled = g_tabs;
    view.applied = g_applied;
    view.label = LB::Words();
    view.labelShown = !view.label.empty();
    view.unconfirmed = g_bar.unconfirmed;
    std::memcpy(view.line, g_text.data(), std::min(g_text.size(), kMaxBytes));
    return view;
}

void PickForDrill(int index) {
    GT::Post([index] { OnPicked(index); });
}

void PickEmojiForDrill(const std::string& name) {
    GT::Post([name] { OnEmojiPicked(name); });
}

void* EmojiButtonForDrill() { return g_bar.built ? g_bar.button : nullptr; }

void ReleaseForDrill() {
    if (!g_bar.built) return;
    const SF::Handle h = g_bar.surface;
    OnReleased();
    SF::Hide(h);
}

unsigned ReleasesForDrill() { return g_releases; }

}  // namespace ui::chat_bar
