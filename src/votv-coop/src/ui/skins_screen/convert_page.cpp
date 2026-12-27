// ui/skins_screen/convert_page.cpp -- the tab "Convert a model": at the left how models are added (Windows' file window,
// or a typed path) over one row a model, at the right the chosen one (convert_pane). The rows are ui/convert_list's and
// outlive the page, and so does the choice. See ui/skins_screen/skins_parts.h.

#include "ui/skins_screen/skins_parts.h"
#include "ui/skins_screen/skins_screen.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/file_window.h"
#include "ui/native_row_list.h"
#include "ui/native_text_field.h"
#include "ui/skins_screen/convert_words.h"
#include "ui/text_columns.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <algorithm>

namespace ui::skins_screen::detail::convert_page {
namespace {

namespace CL  = ui::convert_list;
namespace CW  = ui::convert_words;
namespace NL  = ui::native_row_list;
namespace NS  = ui::native_screen;
namespace NTF = ui::native_text_field;
namespace E   = ue_wrap::engine;
namespace U   = ue_wrap::umg;
namespace P   = ue_wrap::profile;
namespace WC  = ue_wrap::widget_click;

constexpr float kEntryH = 28.f;
constexpr float kTopH = 32.f;      // the button and the field over the list
constexpr float kTopGapPx = 8.f;
constexpr float kChooseW = 160.f;
constexpr float kListW = kWindowW - 2.f * (NS::kNativeRingPx + kInsetPx) - kBodyGapPx - kPaneW;
constexpr float kListH = kBodyH - kTopH - kTopGapPx;
constexpr int32_t kPathChars = 1024;
constexpr size_t kNameColumns = 24;
constexpr size_t kStateColumns = 46;

struct Entry {
    void* edge = nullptr;
    void* face = nullptr;
    void* name = nullptr;
    void* state = nullptr;
    int rank = -1;   // the row the entry shows
};

// A row as it was at the last change: what tells an Add that left something out from any other change.
struct Seen {
    uint32_t id = 0;
    std::string title;
    bool adult = false;
    CL::State state = CL::State::Waiting;
};

std::vector<Entry> g_entries;
void* g_choose = nullptr;
void* g_note = nullptr;
NTF::Field* g_path = nullptr;
uint32_t g_chosen = 0;     // the chosen row's id; this and the two below stay while there is no page
std::vector<Seen> g_seen;
bool g_told = false;       // what the last Add left out is still the footer's line

const CL::Row* RowAt(int rank) {
    const std::vector<CL::Row>& rows = CL::Rows();
    return rank >= 0 && rank < static_cast<int>(rows.size()) ? &rows[static_cast<size_t>(rank)] : nullptr;
}

class Rows : public NL::Owner {
public:
    int Count() override { return static_cast<int>(CL::Rows().size()); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == 0) g_entries.clear();
        Entry e;
        void* const outer = NS::Spawn(L"Overlay", btn);
        void* const frame = outer ? NS::AddFramedBox(outer, NS::RowBg(), 2.f) : nullptr;
        NS::FramedParts parts;
        if (!frame || !NS::FramedBoxParts(frame, parts)) return false;
        e.edge = parts.edge;
        e.face = parts.face;
        void* const slot = U::AddChild(outer, frame);
        void* const line = slot ? NS::Spawn(L"HorizontalBox", frame) : nullptr;
        if (!line) return false;
        U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(slot, P::off::UOverlaySlot_Padding, 0.f, 0.f, 0.f, NS::kListGapPx);
        if (void* const inner = U::AddChild(frame, line)) {
            U::SetSlotAlign(inner, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
            NS::SetSlotPadding(inner, P::off::UOverlaySlot_Padding, kInsetPx, 0.f, kInsetPx, 0.f);
        }
        e.name = NS::AddText(line, L"", 12, NS::Text(), NS::kJustLeft, 1.f);
        e.state = NS::AddText(line, L"", 12, NS::Dim(), NS::kJustRight, 0.f);
        if (!e.name || !e.state) return false;
        g_entries.push_back(e);
        return U::WrapFlat(btn, outer);
    }

    void Bind(int entry, int rank) override {
        const CL::Row* const row = RowAt(rank);
        if (!row) return;
        Entry& e = g_entries[static_cast<size_t>(entry)];
        e.rank = rank;
        const std::wstring name = row->title.empty() ? row->mdl.filename().wstring() : Wide(row->title.c_str());
        E::SetWidgetText(e.name, ui::CutColumns(name, kNameColumns).c_str());
        const convert_pane::StateWords state = convert_pane::StateOf(*row);
        E::SetWidgetText(e.state, ui::CutColumns(Wide(state.text.c_str()), kStateColumns).c_str());
        E::SetTextBlockColorDispatch(e.state, state.colour);
    }

    void Paint(int entry, int rank, bool hovered) override {
        const CL::Row* const row = RowAt(rank);
        if (!row) return;
        Entry& e = g_entries[static_cast<size_t>(entry)];
        const bool chosen = row->id == g_chosen;
        NS::ApplySelectableSkin(e.face, e.edge, hovered, chosen);
        E::SetTextBlockColorDispatch(e.name, NS::PointerLit(hovered, chosen) ? NS::Hover()
                                             : chosen                        ? NS::Value()
                                                                             : NS::Text());
    }

    std::string KeyOf(int) override { return {}; }
    void OnClick(int rank, bool) override;
};

Rows g_owner;
NL::List g_list;

void Rows::OnClick(int rank, bool) {
    const CL::Row* const row = RowAt(rank);
    if (!row) return;
    g_chosen = row->id;
    g_list.RepaintAll();
    convert_pane::Show(row);
}

void OnFiles(std::vector<std::wstring> paths) { CL::Add(paths); }

void OnClicked(void* widget, void*) {
    if (widget == g_choose) ui::file_window::Ask({"", "Half-Life (*.mdl)", "*.mdl", true}, &OnFiles);
}

void OnEntered(void*) { CL::Add({Wide(NTF::Text(g_path).c_str())}); }

bool BuildList(void* column, void* barDonor, void* soundDonor) {
    void* const top = NS::Spawn(L"HorizontalBox", column);
    if (!top) return false;
    if (void* const slot = NS::AddVFill(column, top, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, kTopGapPx);
    void* box = nullptr;
    g_choose = NS::BuildSizedButton(top, soundDonor, Wide(l10n::T("Choose files...")).c_str(), NS::kFooterBtnPx, kChooseW,
                                    kTopH, &box);
    if (!g_choose) return false;
    NS::SetSlotPadding(NS::SlotOf(box), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kTopGapPx, 0.f);
    g_path = NTF::Create(top, Wide(l10n::T("or type a path: .mdl or a folder")).c_str(), kPathChars,
                         kListW - kChooseW - kTopGapPx);
    if (!g_path) return false;
    U::SetSizeBoxHeight(NTF::Box(g_path), kTopH);
    NTF::SetOnSubmit(g_path, &OnEntered, nullptr);

    NL::Spec spec;
    spec.rowH = kEntryH + NS::kListGapPx;
    spec.listH = kListH;
    spec.owner = &g_owner;
    if (!g_list.Build(column, barDonor, spec)) return false;
    g_note = NS::AddText(g_list.Overlay(),
                         Wide(l10n::T("Half-Life player models: .mdl files. If <name>T.mdl lies beside one, it is read "
                                      "too.")).c_str(),
                         12, NS::Dim(), NS::kJustCenter, 0.f);
    if (!g_note) return false;
    U::SetAutoWrapText(g_note, true);
    U::SetSlotAlign(NS::SlotOf(g_note), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(g_note), P::off::UOverlaySlot_Padding, kInsetPx, 0.f, 3.f * kInsetPx, 0.f);
    return WC::BindClicked(g_choose, &OnClicked);
}

// The choice after a change: the chosen row, else the one that stood after it, else the one before; with none, the first.
uint32_t ChoiceAfter(const std::vector<CL::Row>& rows) {
    for (const CL::Row& row : rows)
        if (row.id == g_chosen) return g_chosen;
    if (rows.empty()) return 0;
    size_t at = 0;
    while (at < g_seen.size() && g_seen[at].id != g_chosen) ++at;
    return at < g_seen.size() ? rows[std::min(at, rows.size() - 1)].id : rows.front().id;
}

}  // namespace

bool Build(void* body, void* barDonor, void* soundDonor, convert_pane::WearFn wear) {
    Forget();
    void* const column = NS::Spawn(L"VerticalBox", body);
    void* const side = column ? NS::Spawn(L"SizeBox", body) : nullptr;
    if (!side) return false;
    NS::AddHFill(body, column, 1.f, NS::kFill, NS::kFill);
    U::SetSizeBoxWidth(side, kPaneW);
    if (void* const slot = NS::AddHFill(body, side, 0.f, NS::kFill, NS::kFill))
        NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, kBodyGapPx, 0.f, 0.f, 0.f);
    return BuildList(column, barDonor, soundDonor) && convert_pane::Build(side, soundDonor, wear);
}

void Forget() {
    if (g_choose) WC::Unbind(g_choose);
    NTF::Release(g_path);
    g_path = nullptr;
    g_choose = g_note = nullptr;
    g_list.Forget();
    g_entries.clear();
    convert_pane::Forget();
}

void ListChanged() {
    const std::vector<CL::Row>& rows = CL::Rows();
    std::vector<Seen> now;
    now.reserve(rows.size());
    bool added = false;
    for (const CL::Row& row : rows) {
        now.push_back({row.id, row.title, row.adult, row.state});
        added = added || std::none_of(g_seen.begin(), g_seen.end(), [&](const Seen& s) { return s.id == row.id; });
    }
    const bool same = std::equal(now.begin(), now.end(), g_seen.begin(), g_seen.end(), [](const Seen& a, const Seen& b) {
        return a.id == b.id && a.title == b.title && a.adult == b.adult && a.state == b.state;
    });
    g_told = CL::LastSaid() != CL::Said::Nothing && (same || added);
    g_chosen = ChoiceAfter(rows);
    g_seen = std::move(now);
}

void Show() {
    if (!g_list.Built()) return;
    g_list.Refresh();
    E::SetWidgetVisibility(g_note, CL::Rows().empty() ? 3 : 1);
    const CL::Row* chosen = nullptr;
    for (const CL::Row& row : CL::Rows())
        if (row.id == g_chosen) chosen = &row;
    convert_pane::Show(chosen);
}

void OnShown() { g_list.OnShown(); }

void Blur() {
    NTF::Blur(g_path);
    convert_pane::Blur();
}

std::string FooterLine() {
    if (g_told) return CW::Told(CL::LastSaid());
    const std::vector<CL::Row>& rows = CL::Rows();
    if (rows.empty()) return {};
    const CL::Counts counts = CL::CountsOf(rows);
    char line[192] = "";
    if (l10n::Fmt(line, sizeof(line), l10n::T("%1$d ready, %2$d not made"), counts.ready, counts.notMade) < 0) return {};
    return line;
}

// ---- [dev] the drill's ---------------------------------------------------------------------------------------------

void* PartNow(dev::Part part) {
    switch (part) {
    case dev::Part::MineTab:    return tabs::Button(Tab::Mine);
    case dev::Part::ConvertTab: return tabs::Button(Tab::Convert);
    case dev::Part::Choose:     return g_choose;
    case dev::Part::Convert:    return tabs::ConvertButton();
    default:                    return convert_pane::PartNow(part);
    }
}

void DevLoseRows() {
    std::vector<uint32_t> ids;
    for (const CL::Row& row : CL::Rows()) ids.push_back(row.id);
    for (const uint32_t id : ids) CL::Remove(id);
}

namespace {

int RankOf(uint32_t id) {
    const std::vector<CL::Row>& rows = CL::Rows();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].id == id) return static_cast<int>(i);
    return -1;
}

}  // namespace
}  // namespace ui::skins_screen::detail::convert_page

namespace ui::skins_screen::dev {

namespace page = ui::skins_screen::detail::convert_page;

void* ModelRow(uint32_t id) {
    const int rank = page::RankOf(id);
    if (rank < 0 || !page::g_list.ScrollToRank(rank)) return nullptr;
    return page::g_list.ButtonOfRank(rank);
}

std::wstring ModelRowState(uint32_t id) {
    const int rank = page::RankOf(id);
    for (const page::Entry& e : page::g_entries)
        if (rank >= 0 && e.rank == rank) return detail::Said(e.state);
    return {};
}

uint32_t ModelChosen() { return page::g_chosen; }

void TypeModelName(const std::string& utf8) { detail::convert_pane::TypeName(utf8); }

}  // namespace ui::skins_screen::dev
