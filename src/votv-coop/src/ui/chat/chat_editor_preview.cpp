// ui/chat/chat_editor_preview.cpp -- under the channel editor's rows (ui/chat/chat_editor.h): what the table does as
// sentences, or what the host can do about a table the check refuses; then a picture of the chat as the players see it,
// the tabs, three made-up lines and the input's label. Text and boxes only, no live chat widget. The words are
// coop/comms/chat_words', the label and the tag as the chat itself writes them.

#include "chat_editor_detail.h"

#include "coop/comms/chat_nick_color.h"
#include "coop/comms/chat_words.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"   // ForceLayoutPrepass

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ui::chat_editor::detail {
namespace {

namespace CC = coop::chat_channels;
namespace CW = coop::chat_words;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace U  = ue_wrap::umg;
namespace WF = ui::native_window_frame;

constexpr float kFramePx = 2.f;       // the flat frame's width where the game's border brush is not there
constexpr float kBlockGapPx = 8.f;    // above each framed block
constexpr float kPadX = 12.f, kPadY = 8.f;
constexpr float kTabGapPx = 4.f;
constexpr int32_t kWordsPx = 16, kTabPx = 14;
constexpr uint8_t kCollapsed = 1, kSelfHitTestInvisible = 4;
constexpr int kLines = 3;
constexpr float kTabsPx = 760.f;      // the share of the head row the tabs take, the caption beside them

struct Line {
    void* tag = nullptr;
    void* nick = nullptr;
};

std::array<void*, CC::kMaxRows> g_words{};
std::array<void*, CC::kMaxRows> g_tabs{};      // each tab's box
std::array<void*, CC::kMaxRows> g_tabTexts{};
std::array<Line, kLines> g_lines{};
void* g_label = nullptr;
int g_shownWords = 0;

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.data(), utf8.size()); }

void Show(void* widget, bool shown) {
    if (widget) E::SetWidgetVisibility(widget, shown ? kSelfHitTestInvisible : kCollapsed);
}

ue_wrap::FLinearColor Argb(uint32_t c) {
    return NS::Srgb(static_cast<int>((c >> 16) & 255), static_cast<int>((c >> 8) & 255), static_cast<int>(c & 255));
}

// A framed block in the VerticalBox `column`, `above` under what is over it: the VerticalBox inside it.
void* Block(void* column, const ue_wrap::FLinearColor& fill, float above) {
    void* const box = NS::AddFramedBox(column, fill, kFramePx);
    void* const inner = box ? NS::Spawn(L"VerticalBox", box) : nullptr;
    if (!inner) return nullptr;
    NS::SetSlotPadding(NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f, above,
                       0.f, 0.f);
    void* const slot = U::AddChild(box, inner);
    if (!slot) return nullptr;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, kPadX, kPadY, kPadX, kPadY);
    WF::Passive(box);
    WF::Passive(inner);
    return inner;
}

void* Row(void* column, float above) {
    void* const row = NS::Spawn(L"HorizontalBox", column);
    if (!row) return nullptr;
    NS::SetSlotPadding(NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f, above,
                       0.f, 0.f);
    WF::Passive(row);
    return row;
}

void* Text(void* row, const std::wstring& words, const ue_wrap::FLinearColor& colour) {
    void* const text = NS::AddText(row, words.c_str(), kWordsPx, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    WF::Inert(text);
    return text;
}

bool BuildTab(void* head, size_t k) {
    // The first tab is the one that stands open.
    void* const box = NS::AddFramedBox(head, k == 0 ? NS::RowSel() : NS::RowBg(), kFramePx);
    void* const text = box ? NS::Spawn(P::name::TextBlockClass, box) : nullptr;
    if (!text) return false;
    NS::SetSlotPadding(NS::AddHFill(head, box, 0.f, NS::kFill, NS::kCenter), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f,
                       kTabGapPx, 0.f);
    U::StyleTextBlock(text, kTabPx, k == 0 ? NS::Value() : NS::BtnLabel(), NS::kJustCenter);
    WF::Face(text);
    WF::Inert(text);
    void* const slot = U::AddChild(box, text);
    if (!slot) return false;
    U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
    NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, kPadX, kTabGapPx, kPadX, kTabGapPx);
    WF::Passive(box);
    g_tabs[k] = box;
    g_tabTexts[k] = text;
    return true;
}

// A tab's name, cut so that the tabs that stand fit their share of the row. A name that does not measure stays whole.
void NameTab(void* text, const std::string& name, size_t tabs, bool ownText) {
    const float room = kTabsPx / static_cast<float>(tabs) - 2.f * (kPadX + kFramePx) - kTabGapPx;
    const auto fits = [&](const std::string& candidate) {
        E::SetWidgetText(text, Wide(candidate).c_str(), ownText);
        U::ForceLayoutPrepass(text);
        ue_wrap::FVector2D desired{};
        return !U::WidgetDesiredSize(text, desired) || desired.X <= room;
    };
    E::SetWidgetText(text, Wide(CW::CutName(name, fits)).c_str(), ownText);
}

bool BuildSentences(void* column) {
    void* const inner = Block(column, NS::Black(), kBlockGapPx);
    if (!inner) return false;
    for (void*& line : g_words) {
        line = NS::AddText(inner, L"", kWordsPx, NS::Value(), NS::kJustLeft, 0.f);
        if (!line) return false;
        WF::Face(line);
        WF::Inert(line);
        U::SetAutoWrapText(line, true);
    }
    return true;
}

bool BuildPreview(void* column) {
    void* const inner = Block(column, NS::Panel(), kBlockGapPx);
    void* const head = inner ? Row(inner, 0.f) : nullptr;
    if (!head) return false;
    for (size_t k = 0; k < g_tabs.size(); ++k)
        if (!BuildTab(head, k)) return false;
    void* const caption = NS::AddText(head, Wide(l10n::T("What players see")).c_str(), kTabPx, NS::Amber(), NS::kJustRight,
                                      1.f);
    if (!caption) return false;
    WF::Face(caption);
    WF::Inert(caption);

    // Made-up players, each in the chat's colour of a seat.
    const struct {
        const wchar_t* nick;
        uint8_t slot;
        const char* said;
    } made[kLines] = {
        {L"Vesna: ", 1, l10n::T("come here, look at this")},
        {L"Kira: ", 3, l10n::T("the drone is here")},
        {L"Max: ", 0, l10n::T("on my way")},
    };
    for (size_t i = 0; i < g_lines.size(); ++i) {
        void* const row = Row(inner, i == 0 ? kBlockGapPx : 0.f);
        if (!row) return false;
        g_lines[i].tag = Text(row, L"", NS::Srgb(150, 150, 150));
        g_lines[i].nick = Text(row, made[i].nick, Argb(coop::chat_nick_color::PaletteFor(made[i].slot)));
        if (!g_lines[i].tag || !g_lines[i].nick || !Text(row, Wide(made[i].said), NS::Srgb(236, 236, 236))) return false;
    }

    void* const input = Block(inner, NS::Black(), kBlockGapPx);
    void* const row = input ? Row(input, 0.f) : nullptr;
    if (!row) return false;
    g_label = Text(row, L"", NS::Srgb(255, 128, 0));
    return g_label && Text(row, L" _", NS::Text());
}

}  // namespace

bool BuildWords(void* column) { return BuildSentences(column) && BuildPreview(column); }

void PaintWords(const CC::Table& table, const CC::Refusal& refusal) {
    // A sentence, a tab and a label may hold the host's own name, which is a person's text.
    bool ownText = false;
    for (const CC::Channel& row : table.rows) ownText = ownText || !row.name.empty();

    const std::vector<std::string> words =
        refusal.ok() ? CW::Sentences(table) : std::vector<std::string>{CW::RefusalText(refusal)};
    g_shownWords = 0;
    for (size_t i = 0; i < g_words.size(); ++i) {
        const bool stands = i < words.size();
        Show(g_words[i], stands);
        if (!stands) continue;
        E::SetWidgetText(g_words[i], Wide(words[i]).c_str(), ownText);
        E::SetTextBlockColorDispatch(g_words[i], refusal.ok() ? NS::Value() : NS::Bad());
        ++g_shownWords;
    }

    // Tabs are drawn when any channel has one of its own; the main one is the first.
    std::vector<const CC::Channel*> tabbed;
    for (size_t i = 1; i < table.rows.size(); ++i)
        if (table.rows[i].tab) tabbed.push_back(&table.rows[i]);
    if (!tabbed.empty()) tabbed.insert(tabbed.begin(), &table.rows.front());
    for (size_t k = 0; k < g_tabs.size(); ++k) {
        const bool stands = k < tabbed.size();
        Show(g_tabs[k], stands);
        if (stands) NameTab(g_tabTexts[k], CW::Name(*tabbed[k]), tabbed.size(), ownText);
    }

    // The open tab is the main one: the second line is of another channel that has no tab of its own, so it carries the
    // channel's name, when there is such a channel.
    std::wstring tag;
    for (size_t i = 1; i < table.rows.size() && tag.empty(); ++i)
        if (!table.rows[i].tab) tag = Wide("[" + CW::Name(table.rows[i]) + "] ");
    E::SetWidgetText(g_lines[1].tag, tag.c_str(), ownText);

    const std::string label =
        !table.rows.empty() && CW::NeedsLabel(table) ? CW::Hearers(table.rows.front()) : std::string();
    E::SetWidgetText(g_label, Wide(label).c_str(), ownText);
}

void ForgetWords() {
    g_words = {};
    g_tabs = {};
    g_tabTexts = {};
    g_lines = {};
    g_label = nullptr;
    g_shownWords = 0;
}

void DevWords(DevParts& out) {
    out.lines = g_shownWords;
    for (int i = 0; i < g_shownWords; ++i) out.words[static_cast<size_t>(i)] = g_words[static_cast<size_t>(i)];
}

}  // namespace ui::chat_editor::detail
