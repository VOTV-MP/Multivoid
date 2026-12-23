// ui/chat/chat_suggest.cpp -- see ui/chat/chat_suggest.h.
//
// The command candidates come from coop::commands::CompleteCommandLine over the registry's catalog and the roster's names,
// both read only when the line or the caret moved. Tab writes the highlighted candidate and, with more than one, freezes
// the list and the span it replaces, so each further Tab swaps in the next one, or the one an arrow has highlighted. The
// emoji names are the table's, after a `:` at the line's start or after a space.

#include "ui/chat/chat_suggest.h"

#include "coop/comms/chat_rich.h"
#include "coop/commands/command_complete.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/mute_list.h"
#include "coop/player/roster.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ui::chat_suggest {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace CE = ue_wrap::chat_emoji;

constexpr int kPool = 8;          // rows built
constexpr int kEmojiShown = 7;
constexpr size_t kEmojiReach = 33;  // how far back of the caret a shortcode's `:` is looked for
constexpr float kPadPx = 6.f;
constexpr uint8_t kVisible = 0, kCollapsed = 1, kHitTestInvisible = 3, kSelfHitTestInvisible = 4;

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }
std::wstring Tr(const std::string& msgid) { return coop::text::FromUtf8Lossy(l10n::T(msgid.c_str())); }

struct RowWidgets {
    void* button = nullptr;
    void* back = nullptr;
    void* icon = nullptr;
    void* name = nullptr;
    void* hint = nullptr;
};

struct Panel {
    void* root = nullptr;
    void* usageLine = nullptr;    // the usage and the description, side by side
    void* usage = nullptr;
    void* usageDesc = nullptr;
    RowWidgets rows[kPool];
    void* count = nullptr;
    void* footer = nullptr;
    float textPx = 0.f;
};

Panel g_panel;                    // game thread, as all below
PickFn g_onPick = nullptr;
coop::commands::CompletionResult g_comp;
coop::commands::CompletionResult g_cycleComp;
std::vector<std::string> g_emoji;
size_t g_emojiFrom = 0, g_emojiLen = 0;
int g_sel = 0;
int g_first = 0;                  // the candidate the first row shows
bool g_command = false;           // the line is a command
bool g_up = false;                // the list is on screen
bool g_cycling = false;
bool g_moved = false;             // an arrow moved the highlight since the last Tab
size_t g_cycleAnchor = 0, g_cycleLen = 0;
std::string g_latchText;          // what the list was last derived from
size_t g_latchCaret = 0;
uint32_t g_latchBrush = 0;
bool g_latched = false;

// Dev red (chat_complete_break): completion finds nothing, so Tab has nothing to insert.
bool BreakCompletion() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_complete_break);
    return v;
}

const coop::commands::CompletionResult& Shown() { return g_cycling ? g_cycleComp : g_comp; }

int Total() {
    return g_command ? static_cast<int>(Shown().candidates.size()) : static_cast<int>(g_emoji.size());
}

void ClearState() {
    g_comp = {};
    g_emoji.clear();
    g_sel = 0;
    g_cycling = false;
    g_latched = false;
}

void Collapse(void* w, bool shown, uint8_t visible) {
    if (w) E::SetWidgetVisibility(w, shown ? visible : kCollapsed);
}

void SetRow(int row, const std::wstring& name, const std::wstring& hint, const void* brush, bool selected) {
    RowWidgets& r = g_panel.rows[row];
    E::SetWidgetText(r.name, name.c_str());
    E::SetWidgetText(r.hint, hint.c_str());
    E::SetTextBlockColorDispatch(r.name, selected ? NS::Hover() : NS::Text());
    U::SetImageTint(r.back, selected ? NS::RowSel() : NS::RowBg());
    if (brush) U::SetBrush(r.icon, brush, g_panel.textPx + 2.f);
    Collapse(r.icon, brush != nullptr, kHitTestInvisible);
    E::SetWidgetVisibility(r.button, kVisible);
}

void Render() {
    if (!g_panel.root) return;
    const auto& comp = Shown();
    const bool command = g_command && (!comp.candidates.empty() || !comp.usageLine.empty());
    const bool emoji = !g_command && !g_emoji.empty();
    g_up = command || emoji;
    Collapse(g_panel.root, g_up, kSelfHitTestInvisible);
    if (!g_up) return;

    const int total = Total();
    const int shownMax = g_command ? kPool : kEmojiShown;
    g_first = g_sel >= shownMax ? g_sel - shownMax + 1 : 0;
    const int end = std::min(total, g_first + shownMax);
    for (int i = 0; i < kPool; ++i) {
        const int at = g_first + i;
        if (at >= end) {
            E::SetWidgetVisibility(g_panel.rows[i].button, kCollapsed);
            continue;
        }
        if (g_command) {
            const auto& c = comp.candidates[static_cast<size_t>(at)];
            SetRow(i, W(c.displayText), c.hint.empty() ? std::wstring() : Tr(c.hint), nullptr, at == g_sel);
        } else {
            const std::string& name = g_emoji[static_cast<size_t>(at)];
            SetRow(i, W(":" + name + ":"), std::wstring(), CE::BrushFor(name), at == g_sel);
        }
    }

    const bool usage = command && !comp.usageLine.empty();
    Collapse(g_panel.usageLine, usage, kSelfHitTestInvisible);
    if (usage) {
        E::SetWidgetText(g_panel.usage, W(comp.usageLine).c_str());
        E::SetWidgetText(g_panel.usageDesc,
                         comp.usageDesc.empty() ? L"" : (L"- " + Tr(comp.usageDesc)).c_str());
    }
    const bool more = command && total > shownMax;
    Collapse(g_panel.count, more, kHitTestInvisible);
    if (more) {
        char line[64];
        l10n::Fmt(line, sizeof(line), l10n::T("  ... (%1$d/%2$d)"), g_sel + 1, total);
        E::SetWidgetText(g_panel.count, W(line).c_str());
    }
    Collapse(g_panel.footer, command && !comp.candidates.empty(), kHitTestInvisible);
}

void OnRowClicked(void* widget, void*) {
    for (int i = 0; i < kPool; ++i)
        if (g_panel.rows[i].button == widget) {
            if (g_onPick) g_onPick(g_first + i);
            return;
        }
}

void* AddLine(void* col, const wchar_t* text, const ue_wrap::FLinearColor& colour) {
    void* const t = NS::AddText(col, text, static_cast<int32_t>(g_panel.textPx + 0.5f), colour, NS::kJustLeft, 0.f);
    if (t) NS::SetSlotPadding(NS::SlotOf(t), P::off::UVerticalBoxSlot_Padding, kPadPx, 2.f, kPadPx, 2.f);
    return t;
}

bool BuildRow(void* col, void* tree, RowWidgets& r) {
    r.button = NS::Spawn(P::name::ButtonClass, tree);
    void* const stack = NS::Spawn(L"Overlay", tree);
    r.back = NS::Spawn(L"Image", tree);
    void* const line = NS::Spawn(L"HorizontalBox", tree);
    r.icon = NS::Spawn(L"Image", tree);
    if (!r.button || !stack || !r.back || !line || !r.icon) return false;
    U::SetImageTintRaw(r.back, NS::RowBg());
    U::AddChild(stack, r.back);
    U::SetSlotAlign(NS::SlotOf(r.back), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::AddChild(stack, line);
    U::SetSlotAlign(NS::SlotOf(line), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UOverlaySlot_Padding, kPadPx, 2.f, kPadPx, 2.f);
    NS::AddHFill(line, r.icon, 0.f, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(r.icon), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kPadPx, 0.f);
    const auto px = static_cast<int32_t>(g_panel.textPx + 0.5f);
    r.name = NS::AddText(line, L"", px, NS::Text(), NS::kJustLeft, 0.f);
    r.hint = NS::AddText(line, L"", px, NS::Dim(), NS::kJustLeft, 1.f);   // the rest of the row: a long one stops at its edge
    if (!r.name || !r.hint) return false;
    NS::SetSlotPadding(NS::SlotOf(r.hint), P::off::UHorizontalBoxSlot_Padding, 2.f * kPadPx, 0.f, 0.f, 0.f);
    for (void* w : {stack, r.back, line, r.icon, r.name, r.hint}) E::SetWidgetVisibility(w, kHitTestInvisible);
    if (!U::WrapFlat(r.button, stack) || !U::AddChild(col, r.button)) return false;
    E::SetWidgetVisibility(r.button, kCollapsed);
    return WC::BindClicked(r.button, &OnRowClicked);
}

Edit Insert(const coop::commands::CompletionResult& comp, int index, bool cycle) {
    const auto& candidate = comp.candidates[static_cast<size_t>(index)];
    const bool single = comp.candidates.size() == 1;
    Edit edit;
    edit.text = candidate.insertText;
    if (candidate.appendSpace && (!cycle || single)) edit.text.push_back(' ');
    if (cycle && !single) {
        if (!g_cycling) {
            g_cycleComp = comp;
            g_cycleAnchor = 1 + comp.replaceFrom;
            g_cycleLen = comp.replaceLen;
            g_cycling = true;
        }
        edit.from = g_cycleAnchor;
        edit.len = g_cycleLen;
        g_cycleLen = edit.text.size();   // what the next one replaces
    } else {
        // A pick while a Tab cycle is under way replaces what the cycle inserted, not the partial token the cycle
        // began with.
        edit.from = g_cycling ? g_cycleAnchor : 1 + comp.replaceFrom;
        edit.len = g_cycling ? g_cycleLen : comp.replaceLen;
        g_cycling = false;
    }
    return edit;
}

Edit EmojiInsert(int index) {
    return Edit{g_emojiFrom, g_emojiLen, ":" + g_emoji[static_cast<size_t>(index)] + ": "};
}

void RefreshEmoji(const std::string& line, size_t caret) {
    const std::string upToCaret = line.substr(0, caret);
    const uint32_t brushes = CE::BrushRevision();
    if (g_latched && caret == g_latchCaret && brushes == g_latchBrush && upToCaret == g_latchText) return;
    g_latchText = upToCaret;
    g_latchCaret = caret;
    g_latchBrush = brushes;
    g_latched = true;
    g_emoji.clear();
    g_sel = 0;

    int colon = -1;
    const int reach = static_cast<int>(caret > kEmojiReach ? caret - kEmojiReach : 0);
    for (int i = static_cast<int>(caret) - 1; i >= reach; --i) {
        if (line[static_cast<size_t>(i)] == ':') {
            if (i == 0 || line[static_cast<size_t>(i) - 1] == ' ') colon = i;
            break;
        }
        if (!coop::chat_rich::IsEmoteChar(line[static_cast<size_t>(i)])) break;
    }
    if (colon < 0) return;
    const size_t prefix = caret - static_cast<size_t>(colon) - 1;
    if (prefix < 1) return;
    g_emoji = CE::Suggest(std::string_view(line).substr(static_cast<size_t>(colon) + 1, prefix));
    g_emojiFrom = static_cast<size_t>(colon);
    g_emojiLen = caret - static_cast<size_t>(colon);
}

// The seated players completion may name.
std::vector<coop::commands::PlayerHint> PlayersOf(const coop::roster::Snapshot& snapshot) {
    std::vector<coop::commands::PlayerHint> players;
    players.reserve(static_cast<size_t>(std::max(0, snapshot.count)));
    for (int i = 0; i < snapshot.count; ++i) {
        const auto& row = snapshot.rows[i];
        if (!row.connected) continue;
        coop::commands::PlayerHint hint{row.nick, row.playerNo};
        hint.muted = row.muted;
        players.push_back(std::move(hint));
    }
    return players;
}

// The muted players who are away, added on the host, which holds the mute records, so /unmute can offer them.
void AddAway(const coop::roster::Snapshot& snapshot, std::vector<coop::commands::PlayerHint>& players) {
    for (const coop::mute_list::Entry& e : coop::mute_list::List()) {
        bool seated = false;
        for (int i = 0; i < snapshot.count && !seated; ++i)
            seated = snapshot.rows[i].connected && std::string_view(snapshot.rows[i].playerId) == e.id;
        if (seated) continue;
        coop::commands::PlayerHint hint{e.nick, 0};
        hint.muted = true;
        hint.away = true;
        hint.shortId = std::string(e.id).substr(0, 8);
        players.push_back(std::move(hint));
    }
}

void RefreshCommand(const std::string& line, size_t caret) {
    const size_t clamped = std::clamp<size_t>(caret, 1, line.size());
    const std::string_view afterSlash(line.data() + 1, clamped - 1);
    if (g_latched && clamped == g_latchCaret && afterSlash == g_latchText) return;

    // No catalog yet (the game thread has not built it): nothing is latched, so the next edit asks again.
    const auto catalog = coop::command_sync::CompletionSnapshot();
    if (!catalog) {
        g_comp = {};
        g_latched = false;
        return;
    }
    g_latchText.assign(afterSlash);
    g_latchCaret = clamped;
    g_latched = true;
    g_sel = 0;
    if (BreakCompletion()) {
        g_comp = {};
        return;
    }
    coop::roster::Snapshot snapshot;
    coop::roster::GetSnapshot(snapshot);
    std::vector<coop::commands::PlayerHint> players = PlayersOf(snapshot);
    g_comp = coop::commands::CompleteCommandLine(*catalog, afterSlash, players);
    // The store is copied and sorted only for a word it can complete.
    if (g_comp.mutedWord && snapshot.localIsHost) {
        AddAway(snapshot, players);
        g_comp = coop::commands::CompleteCommandLine(*catalog, afterSlash, players);
    }
}

}  // namespace

bool Build(void* parent, void* tree, float width, float textPx, PickFn onPick) {
    Forget();
    g_onPick = onPick;
    g_panel.textPx = textPx;
    void* const box = NS::Spawn(L"SizeBox", tree);
    void* const stack = box ? NS::Spawn(L"Overlay", tree) : nullptr;
    void* const back = stack ? NS::Spawn(L"Image", tree) : nullptr;
    void* const col = back ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    if (!col) return false;
    U::SetSizeBoxWidth(box, width);
    U::SetContent(box, stack);
    U::SetImageTintRaw(back, NS::Panel());
    U::AddChild(stack, back);
    U::SetSlotAlign(NS::SlotOf(back), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::AddChild(stack, col);
    U::SetSlotAlign(NS::SlotOf(col), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    E::SetWidgetVisibility(back, kHitTestInvisible);
    E::SetWidgetVisibility(stack, kSelfHitTestInvisible);
    E::SetWidgetVisibility(col, kSelfHitTestInvisible);

    g_panel.usageLine = NS::Spawn(L"HorizontalBox", tree);
    if (!g_panel.usageLine || !U::AddChild(col, g_panel.usageLine)) return false;
    NS::SetSlotPadding(NS::SlotOf(g_panel.usageLine), P::off::UVerticalBoxSlot_Padding, kPadPx, 2.f, kPadPx, 2.f);
    const auto px = static_cast<int32_t>(textPx + 0.5f);
    g_panel.usage = NS::AddText(g_panel.usageLine, L"", px, NS::Accent(), NS::kJustLeft, 0.f);
    g_panel.usageDesc = NS::AddText(g_panel.usageLine, L"", px, NS::Text(), NS::kJustLeft, 1.f);
    if (!g_panel.usage || !g_panel.usageDesc || !U::SetAutoWrapText(g_panel.usageDesc, true)) return false;
    NS::SetSlotPadding(NS::SlotOf(g_panel.usageDesc), P::off::UHorizontalBoxSlot_Padding, kPadPx, 0.f, 0.f, 0.f);
    for (RowWidgets& r : g_panel.rows)
        if (!BuildRow(col, tree, r)) return false;
    g_panel.count = AddLine(col, L"", NS::Dim());
    const std::wstring keys = coop::text::FromUtf8Lossy(l10n::T("Tab = complete, Up/Down = choose, click = pick"));
    g_panel.footer = AddLine(col, keys.c_str(), NS::Dim());
    if (!g_panel.count || !g_panel.footer || !U::AddChild(parent, box)) return false;
    E::SetWidgetVisibility(box, kCollapsed);
    g_panel.root = box;
    return true;
}

void Forget() {
    for (const RowWidgets& r : g_panel.rows)
        if (r.button) WC::Unbind(r.button);
    g_panel = Panel{};
    g_onPick = nullptr;
    g_up = false;
    ClearState();
}

void Refresh(const std::string& line, std::optional<size_t> caret) {
    if (!caret) {
        ClearState();
        Render();
        return;
    }
    const bool command = !line.empty() && line[0] == '/';
    if (command != g_command) {
        ClearState();
        g_command = command;
    }
    const size_t at = std::min(*caret, line.size());
    if (command) RefreshCommand(line, at);
    else RefreshEmoji(line, at);
    Render();
}

bool Up() { return g_up; }

void StopCycle() { g_cycling = false; }
bool Cycling() { return g_cycling; }

bool Move(int direction) {
    // Over the list on screen: during a Tab cycle that is the frozen one, and the cycle stands.
    const int n = Total();
    if (n <= 0) return false;
    g_sel = (g_sel + direction + n) % n;
    g_moved = true;
    Render();
    return true;
}

std::optional<Edit> Tab() {
    std::optional<Edit> edit;
    if (g_command) {
        const auto& source = Shown();
        const int n = static_cast<int>(source.candidates.size());
        if (n == 0) return edit;
        if (g_cycling && !g_moved) g_sel = (g_sel + 1) % n;
        g_moved = false;
        g_sel = std::clamp(g_sel, 0, n - 1);
        edit = Insert(source, g_sel, true);
    } else if (!g_emoji.empty()) {
        edit = EmojiInsert(std::clamp(g_sel, 0, static_cast<int>(g_emoji.size()) - 1));
    }
    Render();
    return edit;
}

std::optional<Edit> Pick(int index) {
    std::optional<Edit> edit;
    if (index < 0 || index >= Total()) return edit;
    g_sel = index;
    if (g_command) edit = Insert(Shown(), index, false);
    else edit = EmojiInsert(index);
    Render();
    return edit;
}

}  // namespace ui::chat_suggest
