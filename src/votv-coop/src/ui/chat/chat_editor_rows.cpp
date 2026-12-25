// ui/chat/chat_editor_rows.cpp -- the channel editor's table: the column heads, one row of controls for each of the most
// channels there can be, and [Add a channel] (ui/chat/chat_editor.h). The rows' widgets stand for places, not channels: a
// row moved or removed moves the draft, and the cells are painted again from it. Rows past the last channel are collapsed.
// The first place is the main channel's, so what it never has is never built for it.

#include "chat_editor_detail.h"

#include "coop/comms/chat_words.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace ui::chat_editor::detail {
namespace {

namespace CC = coop::chat_channels;
namespace CW = coop::chat_words;
namespace E  = ue_wrap::engine;
namespace NR = ui::native_screen_rows;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SB = ue_wrap::slate_brush;
namespace TF = ui::native_text_field;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

// The columns, left to right, and the gap after each.
constexpr float kColUp = 44.f, kColName = 220.f, kColHearers = 150.f, kColFar = 130.f, kColSign = 100.f, kColTab = 90.f,
                kColOver = 100.f, kColRemove = 40.f, kColGap = 8.f;
constexpr float kRowPx = 40.f;          // the height of the settings box a row's field is
constexpr float kMetresW = 70.f;        // holds four digits
constexpr float kButtonH = 28.f;
constexpr float kAddW = 200.f;
constexpr float kAddGapPx = 6.f;        // above [Add a channel], and between it and the count
constexpr int32_t kTextPx = 14;
constexpr uint8_t kVisible = 0, kCollapsed = 1, kSelfHitTestInvisible = 4;

struct Row {
    void*      block = nullptr;      // the row and its divider
    void*      up = nullptr;         // none in the first two places
    TF::Field* name = nullptr;
    void*      hearers = nullptr;
    TF::Field* metres = nullptr;
    void*      unit = nullptr;       // the "m" behind the number
    void*      anywhere = nullptr;
    void*      sign = nullptr;       // none for the main channel, as the tab's check and the X
    void*      tab = nullptr;
    void*      tabImage = nullptr;
    void*      overhead = nullptr;
    void*      overheadImage = nullptr;
    void*      remove = nullptr;
};

std::array<Row, CC::kMaxRows> g_rows;
void* g_add = nullptr;
void* g_count = nullptr;
RowHost g_host;

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.data(), utf8.size()); }

void* Ctx(size_t i) { return reinterpret_cast<void*>(static_cast<uintptr_t>(i)); }
size_t IndexOf(void* ctx) { return static_cast<size_t>(reinterpret_cast<uintptr_t>(ctx)); }

// What the name field of a channel reads: a preset's word in the host's language, else the host's own name.
std::string ShownName(const CC::Channel& c) { return c.word != CC::Word::None ? CW::Name(c) : c.name; }

void Show(void* widget, bool shown, uint8_t as) {
    if (widget) E::SetWidgetVisibility(widget, shown ? as : kCollapsed);
}

// A button the keyboard never holds: Space would press a focused one.
void NoFocus(void* button) {
    if (button) *(reinterpret_cast<uint8_t*>(button) + P::off::UButton_IsFocusable) = 0;
}

bool Bind(void* button) {
    NoFocus(button);
    return button && WC::BindClicked(button, g_host.clicked);
}

// A column's cell of `width` in the HorizontalBox `row`: the HorizontalBox its control goes into. Null when it did not
// spawn.
void* Cell(void* row, float width) {
    void* const box = NS::Spawn(L"SizeBox", row);
    void* const line = box ? NS::Spawn(L"HorizontalBox", box) : nullptr;
    if (!line) return nullptr;
    U::SetSizeBoxWidth(box, width);
    U::SetContent(box, line);
    NS::SetSlotPadding(NS::AddHFill(row, box, 0.f, NS::kFill, NS::kCenter), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f,
                       kColGap, 0.f);
    WF::Passive(box);
    WF::Passive(line);
    return line;
}

void* Words(void* line, const char* utf8, const ue_wrap::FLinearColor& colour) {
    void* const text = NS::AddText(line, Wide(utf8).c_str(), kTextPx, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    WF::Face(text);
    WF::Inert(text);
    NS::SetHSlot(NS::SlotOf(text), 0.f, NS::kLeft, NS::kCenter);
    return text;
}

// A small button of the frame's look in the HorizontalBox `line`.
void* SmallButton(void* line, const WF::Frame& frame, const char* label, float width) {
    void* const box = NS::Spawn(L"SizeBox", line);
    void* const btn = box ? NS::Spawn(P::name::ButtonClass, box) : nullptr;
    void* const text = btn ? NS::Spawn(P::name::TextBlockClass, btn) : nullptr;
    if (!text) return nullptr;
    U::SetSizeBoxWidth(box, width);
    U::SetSizeBoxHeight(box, kButtonH);
    if (frame.haveArt) {
        SB::ButtonLook look;
        look.face = frame.art.button;
        look.clickSound = frame.art.clickSound;
        look.rolloverSound = frame.art.rolloverSound;
        SB::SetButtonStyle(btn, look);
    }
    U::StyleTextBlock(text, kTextPx, NS::BtnLabel(), NS::kJustCenter);
    WF::Face(text);
    E::SetWidgetText(text, Wide(label).c_str());
    U::SetContent(btn, text);
    U::SetSlotAlign(NS::SlotOf(text), P::off::UButtonSlot_HAlign, P::off::UButtonSlot_VAlign, NS::kCenter, NS::kCenter);
    U::SetContent(box, btn);
    NS::AddHFill(line, box, 0.f, NS::kLeft, NS::kCenter);
    WF::Passive(box);
    return btn;
}

// ---- the fields' events ----

void CleanRow(size_t i) {
    CC::Table& draft = *g_host.draft;
    if (i >= draft.rows.size() || !g_rows[i].name) return;
    CC::Channel& c = draft.rows[i];
    if (c.word == CC::Word::None) c.name = CleanName(c.name);
    if (TF::Text(g_rows[i].name) != ShownName(c)) TF::SetText(g_rows[i].name, ShownName(c));
    g_host.changed();
}

void OnName(void* ctx) {
    const size_t i = IndexOf(ctx);
    CC::Table& draft = *g_host.draft;
    if (i >= draft.rows.size()) return;
    CC::Channel& c = draft.rows[i];
    std::string text = TF::Text(g_rows[i].name);
    if (text == ShownName(c)) return;   // a painted name, and a preset's word left as it is
    // The box counts characters; the table counts bytes, so a name over the byte cap is cut back in the box.
    const bool over = text.size() > CC::kMaxNameBytes;
    if (over) text = coop::text::CapUtf8Bytes(std::move(text), CC::kMaxNameBytes);
    c.word = CC::Word::None;
    c.name = text;
    if (over) TF::SetText(g_rows[i].name, text);
    g_host.changed();
}

void OnNameLeft(void* ctx) { CleanRow(IndexOf(ctx)); }

void OnMetres(void* ctx) {
    const size_t i = IndexOf(ctx);
    CC::Table& draft = *g_host.draft;
    if (i >= draft.rows.size() || draft.rows[i].metres == 0) return;
    const auto metres = static_cast<uint16_t>(TF::Number(g_rows[i].metres));
    if (metres == draft.rows[i].metres) return;
    draft.rows[i].metres = metres;
    g_host.changed();
}

// The caret goes into a new row's name once the click that added it is over.
void FocusName(size_t i) {
    ue_wrap::game_thread::Post([i] {
        if (i < g_rows.size() && g_rows[i].name) TF::Focus(g_rows[i].name);
    });
}

// ---- the build ----

bool BuildHeads(void* table) {
    void* const row = NS::Spawn(L"HorizontalBox", table);
    if (!row) return false;
    NS::AddVFill(table, row, 0.f, NS::kFill, NS::kTop);
    WF::Passive(row);
    const std::pair<const char*, float> heads[] = {
        {"", kColUp},
        {l10n::Tc("chat editor column", "Name"), kColName},
        {l10n::Tc("chat editor column", "Who hears"), kColHearers},
        {l10n::Tc("chat editor column", "How far"), kColFar},
        {l10n::Tc("chat editor column", "First sign"), kColSign},
        {l10n::Tc("chat editor column", "Own tab"), kColTab},
        {l10n::Tc("chat editor column", "Over the head"), kColOver},
    };
    for (const auto& [label, width] : heads) {
        void* const box = NS::Spawn(L"SizeBox", row);
        void* const text = box ? NS::Spawn(P::name::TextBlockClass, box) : nullptr;
        if (!text) return false;
        U::SetSizeBoxWidth(box, width);
        U::StyleTextBlock(text, kTextPx, NS::Accent(), NS::kJustLeft);
        WF::Face(text);
        WF::Inert(text);
        E::SetWidgetText(text, Wide(label).c_str());
        U::SetAutoWrapText(text, true);
        U::SetContent(box, text);
        NS::SetSlotPadding(NS::AddHFill(row, box, 0.f, NS::kFill, NS::kCenter), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f,
                           kColGap, 0.f);
        WF::Passive(box);
    }
    return NR::AddDivider(table) != nullptr;
}

bool BuildRow(void* table, const WF::Frame& frame, size_t i) {
    Row& r = g_rows[i];
    r.block = NS::Spawn(L"VerticalBox", table);
    void* const height = r.block ? NS::Spawn(L"SizeBox", r.block) : nullptr;
    void* const row = height ? NS::Spawn(L"HorizontalBox", height) : nullptr;
    if (!row) return false;
    NS::AddVFill(table, r.block, 0.f, NS::kFill, NS::kTop);
    U::SetSizeBoxHeight(height, kRowPx);
    U::SetContent(height, row);
    NS::AddVFill(r.block, height, 0.f, NS::kFill, NS::kTop);
    WF::Passive(r.block);
    WF::Passive(height);
    WF::Passive(row);
    if (!NR::AddDivider(r.block)) return false;

    void* const up = Cell(row, kColUp);
    void* const name = up ? Cell(row, kColName) : nullptr;
    void* const hearers = name ? Cell(row, kColHearers) : nullptr;
    void* const far = hearers ? Cell(row, kColFar) : nullptr;
    void* const sign = far ? Cell(row, kColSign) : nullptr;
    void* const tab = sign ? Cell(row, kColTab) : nullptr;
    void* const over = tab ? Cell(row, kColOver) : nullptr;
    void* const remove = over ? Cell(row, kColRemove) : nullptr;
    if (!remove) return false;

    if (i >= 2 && !Bind(r.up = SmallButton(up, frame, l10n::Tc("chat editor", "Up"), kColUp))) return false;

    // A character is one byte at least, so no name the box takes is over the cap by more than the cut removes.
    r.name = TF::Create(name, L"", static_cast<int32_t>(CC::kMaxNameBytes), kColName, false, nullptr,
                        /*selectAllOnFocus=*/false);
    if (!r.name) return false;
    TF::SetOnChange(r.name, &OnName, Ctx(i));
    TF::SetOnFocusMoved(r.name, &OnNameLeft, Ctx(i));

    NR::Row control;
    control.controls = hearers;
    if (!Bind(r.hearers = NR::BuildValueButton(control, L"", kColHearers))) return false;

    r.metres = TF::Create(far, L"", 4, kMetresW, false, nullptr, /*selectAllOnFocus=*/false);
    if (!r.metres) return false;
    TF::SetDigits(r.metres, 1, CC::kMaxMetres);
    TF::SetOnChange(r.metres, &OnMetres, Ctx(i));
    r.unit = Words(far, l10n::Tc("chat editor", "m"), NS::Text());
    r.anywhere = Words(far, l10n::T("anywhere"), NS::Dim());
    if (!r.unit || !r.anywhere) return false;
    NS::SetSlotPadding(NS::SlotOf(r.unit), P::off::UHorizontalBoxSlot_Padding, kAddGapPx, 0.f, 0.f, 0.f);

    if (i == 0) {
        if (!Words(sign, l10n::T("not needed"), NS::Dim()) || !Words(tab, l10n::Tc("chat tab", "main"), NS::Dim()))
            return false;
    } else {
        control.controls = sign;
        if (!Bind(r.sign = NR::BuildValueButton(control, L"", kColSign))) return false;
        control.controls = tab;
        if (!Bind(r.tab = NR::BuildCheckButton(control, &r.tabImage))) return false;
    }

    control.controls = over;
    if (!Bind(r.overhead = NR::BuildCheckButton(control, &r.overheadImage))) return false;

    if (i > 0) {
        r.remove = SmallButton(remove, frame, "X", kColRemove);
        if (!Bind(r.remove)) return false;
        NS::TintDanger(r.remove);
    }
    return true;
}

// The next of "none" and the signs no other channel has.
char NextSign(const CC::Table& table, size_t i) {
    const size_t at = table.rows[i].sign == 0 ? 0 : CC::kSigns.find(table.rows[i].sign) + 1;
    for (size_t k = at; k < CC::kSigns.size(); ++k) {
        bool taken = false;
        for (size_t j = 0; j < table.rows.size(); ++j) taken = taken || (j != i && table.rows[j].sign == CC::kSigns[k]);
        if (!taken) return CC::kSigns[k];
    }
    return 0;
}

}  // namespace

std::string CleanName(const std::string& name) {
    std::wstring wide = coop::text::FilterNameChars(Wide(name));
    // Every space is one UTF-16 unit.
    while (!wide.empty() && coop::text::IsSpaceSeparator(wide.back())) wide.pop_back();
    while (!wide.empty() && coop::text::IsSpaceSeparator(wide.front())) wide.erase(wide.begin());
    return coop::text::ToUtf8(wide);
}

bool BuildRows(void* column, const WF::Frame& frame, const RowHost& host) {
    g_host = host;
    void* const table = NR::BuildSection(column, nullptr);
    if (!table || !BuildHeads(table)) return false;
    for (size_t i = 0; i < g_rows.size(); ++i)
        if (!BuildRow(table, frame, i)) return false;

    void* const line = NS::Spawn(L"HorizontalBox", column);
    if (!line) return false;
    NS::SetSlotPadding(NS::AddVFill(column, line, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f,
                       kAddGapPx, 0.f, 0.f);
    WF::Passive(line);
    g_add = SmallButton(line, frame, l10n::T("Add a channel"), kAddW);
    g_count = Words(line, "", NS::Dim());
    if (!Bind(g_add) || !g_count) return false;
    NS::SetSlotPadding(NS::SlotOf(g_count), P::off::UHorizontalBoxSlot_Padding, kAddGapPx, 0.f, 0.f, 0.f);
    return true;
}

void PaintRows() {
    const CC::Table& draft = *g_host.draft;
    for (size_t i = 0; i < g_rows.size(); ++i) {
        const Row& r = g_rows[i];
        const bool stands = i < draft.rows.size();
        Show(r.block, stands, kSelfHitTestInvisible);
        if (!stands) continue;
        const CC::Channel& c = draft.rows[i];
        if (TF::Text(r.name) != ShownName(c)) TF::SetText(r.name, ShownName(c));
        const bool nearby = c.metres != 0;
        NR::SetValueText(r.hearers, Wide(nearby ? l10n::Tc("chat hearers", "Nearby")
                                                : l10n::Tc("chat hearers", "Everyone")).c_str());
        Show(TF::Box(r.metres), nearby, kVisible);
        if (nearby && TF::Text(r.metres) != std::to_string(c.metres)) TF::SetText(r.metres, std::to_string(c.metres));
        Show(r.unit, nearby, kSelfHitTestInvisible);
        Show(r.anywhere, !nearby, kSelfHitTestInvisible);
        if (r.sign) {
            const char sign[] = {c.sign, '\0'};
            NR::SetValueText(r.sign, Wide(c.sign != 0 ? sign : l10n::Tc("chat sign", "none")).c_str());
        }
        if (r.tabImage) NR::SetCheck(r.tabImage, c.tab);
        NR::SetCheck(r.overheadImage, c.overhead);
    }
    char count[64];
    l10n::Fmt(count, sizeof(count), l10n::T("%1$d of %2$d"), static_cast<int>(draft.rows.size()), CC::kMaxRows);
    E::SetWidgetText(g_count, Wide(count).c_str());
    WF::SetButtonEnabled(g_add, draft.rows.size() < static_cast<size_t>(CC::kMaxRows));
}

bool ClickRows(void* widget) {
    CC::Table& draft = *g_host.draft;
    if (widget == g_add) {
        if (draft.rows.size() >= static_cast<size_t>(CC::kMaxRows)) return true;
        CC::Channel added;
        added.tab = true;
        added.overhead = true;
        draft.rows.push_back(added);
        FocusName(draft.rows.size() - 1);
        return true;
    }
    for (size_t i = 0; i < draft.rows.size() && i < g_rows.size(); ++i) {
        const Row& r = g_rows[i];
        CC::Channel& c = draft.rows[i];
        if (widget == r.up) std::swap(draft.rows[i], draft.rows[i - 1]);
        else if (widget == r.hearers) c.metres = c.metres != 0 ? 0 : CC::kNearbyMetres;
        else if (widget == r.sign) c.sign = NextSign(draft, i);
        else if (widget == r.tab) c.tab = !c.tab;
        else if (widget == r.overhead) c.overhead = !c.overhead;
        else if (widget == r.remove) draft.rows.erase(draft.rows.begin() + static_cast<std::ptrdiff_t>(i));
        else continue;
        return true;
    }
    return false;
}

bool LeaveFields() {
    for (size_t i = 0; i < g_rows.size(); ++i) {
        const Row& r = g_rows[i];
        if (r.name && TF::Focused(r.name)) {
            TF::Blur(r.name);
            CleanRow(i);
            return true;
        }
        if (r.metres && TF::Focused(r.metres)) {
            TF::Blur(r.metres);
            return true;
        }
    }
    return false;
}

void ForgetRows() {
    for (Row& r : g_rows) {
        for (void* button : {r.up, r.hearers, r.sign, r.tab, r.overhead, r.remove})
            if (button) WC::Unbind(button);
        TF::Release(r.name);
        TF::Release(r.metres);
        r = Row{};
    }
    if (g_add) WC::Unbind(g_add);
    g_add = g_count = nullptr;
    g_host = RowHost{};
}

void DevRows(DevParts& out) {
    out.rows = static_cast<int>(g_host.draft->rows.size());
    out.add = g_add;
    for (size_t i = 0; i < g_host.draft->rows.size() && i < g_rows.size(); ++i) {
        const Row& r = g_rows[i];
        // The box in the field's SizeBox is what a pointer hovers.
        out.row[i] = {U::ChildAt(TF::Box(r.name), 0), TF::Text(r.name), TF::Focused(r.name), r.sign};
    }
}

}  // namespace ui::chat_editor::detail
