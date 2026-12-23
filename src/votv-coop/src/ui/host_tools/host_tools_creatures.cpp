// ui/host_tools/host_tools_creatures.cpp -- see ui/host_tools/host_tools_creatures.h.

#include "ui/host_tools/host_tools_creatures.h"

#include "coop/dev/dev_gate.h"
#include "coop/dev/spawn_npc.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_tools/dev_creature_entries.h"
#include "ui/host_tools/host_tools_list_entry.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/native_row_list.h"
#include "ui/native_screen.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <vector>

namespace ui::host_tools {
namespace {

namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace RK = ui::host_tools::row_kit;
namespace SN = coop::dev::spawn_npc;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WF = ui::native_window_frame;

constexpr float kRowH = 26.f;
constexpr float kListH = 648.f;   // what the two-pane body leaves under the strip, with no search box
constexpr float kPanePadPx = 14.f;
constexpr int32_t kNamePx = 28;

constexpr const char* kGameOwn = L10N_MARK("The game's own creature: every player sees it.");

struct Creature {
    std::string name;       // the game's own name, shown as it is
    const char* sentence;   // what it does, a msgid; null for a developer's entry
    void (*spawn)();
};

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

class Creatures final : public Tab, public ui::native_row_list::Owner {
public:
    const char* Name() const override { return L10N_MARK("Creatures"); }
    bool Offered() const override { return coop::dev_gate::Allowed(); }
    bool TwoPane() const override { return true; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override {}
    void Tick() override {}
    void Forget() override;

    int Count() override { return static_cast<int>(rows_.size()); }
    bool BuildEntry(int entry, void* btn) override;
    void Bind(int entry, int rank) override;
    void Paint(int entry, int rank, bool hovered) override;
    std::string KeyOf(int) override { return std::string(); }   // a double click is two clicks
    void OnClick(int rank, bool doubled) override;

    int RankOf(const std::string& name) const;
    void Spawn();

    // ---- what the drill reads
    bool Built() const { return built_; }
    ui::native_row_list::List* BuiltList() { return built_ ? &list_ : nullptr; }
    const std::string& Picked() const { return picked_; }
    void* button_ = nullptr;

private:
    struct Entry {
        list_entry::Widgets widgets;
        std::string name;
        int look = -1;
    };

    void Fill();
    void ShowPicked();

    ui::native_row_list::List list_;
    std::vector<Creature> rows_;
    std::vector<Entry> entries_;
    std::string picked_;
    bool built_ = false;
    void* pick_ = nullptr;     // the sentence shown with nothing picked
    void* body_ = nullptr;
    void* title_ = nullptr;
    void* sentence_ = nullptr;
};

Creatures g_creatures;

void OnSpawnClicked(void*, void*) { g_creatures.Spawn(); }

// The creatures are the game's own, so a label here is a plain name, never a msgid.
void Creatures::Fill() {
    rows_ = {
        {"kerfurOmega", kGameOwn, &SN::SpawnKerfurOmega},
        {"killerWisp", kGameOwn, &SN::SpawnKillerWisp},
        {"ventCrawler", kGameOwn, &SN::SpawnVentCrawler},
        {"geomOcta", L10N_MARK("Its beam and blast run on the host."), &SN::SpawnGeomOcta},
        {"Eyer", L10N_MARK("It stalks you; the other players see a harmless copy."), &SN::SpawnEyer},
    };
    for (auto& entry : dev_creatures::DevEntries()) rows_.push_back({std::move(entry.first), nullptr, entry.second});
    list_.Refresh();
}

int Creatures::RankOf(const std::string& name) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].name == name) return static_cast<int>(i);
    return -1;
}

bool Creatures::BuildEntry(int entry, void* btn) {
    if (entry == 0) entries_.clear();
    Entry e;
    if (!list_entry::Build(btn, false, false, e.widgets)) return false;
    entries_.push_back(e);
    return true;
}

void Creatures::Bind(int entry, int rank) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const std::string& name = rows_[static_cast<size_t>(rank)].name;
    if (name == e.name) return;
    e.name = name;
    E::SetWidgetText(e.widgets.name, Wide(name).c_str());
}

void Creatures::Paint(int entry, int rank, bool hovered) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const list_entry::Look look = rows_[static_cast<size_t>(rank)].name == picked_ ? list_entry::Look::Picked
                                  : hovered ? list_entry::Look::Hovered : list_entry::Look::Plain;
    if (static_cast<int>(look) == e.look) return;
    e.look = static_cast<int>(look);
    list_entry::Paint(e.widgets, look);
}

void Creatures::OnClick(int rank, bool) {
    if (rank < 0 || rank >= Count()) return;
    const std::string& name = rows_[static_cast<size_t>(rank)].name;
    if (name == picked_) return;
    picked_ = name;
    list_.RepaintAll();
    ShowPicked();
}

void Creatures::ShowPicked() {
    const int rank = RankOf(picked_);
    RK::SetShown(pick_, rank < 0);
    RK::SetShown(body_, rank >= 0);
    if (rank < 0) return;
    const Creature& c = rows_[static_cast<size_t>(rank)];
    RK::SetText(title_, c.name);
    RK::SetText(sentence_, c.sentence ? std::string(l10n::T(c.sentence)) : std::string());
    RK::SetShown(sentence_, c.sentence != nullptr);
}

// The spawn itself asks dev_gate again, so a click that outlived the right does nothing.
void Creatures::Spawn() {
    const int rank = RankOf(picked_);
    if (rank >= 0 && coop::dev_gate::Allowed()) rows_[static_cast<size_t>(rank)].spawn();
}

bool Creatures::Build(const TabParts& parts) {
    ui::native_row_list::Spec spec;
    spec.rowH = kRowH;
    spec.listH = kListH;
    spec.owner = this;
    if (!list_.Build(parts.list, parts.barDonor, spec)) return false;

    void* const column = parts.detail;
    pick_ = NS::AddText(column, Wide(l10n::T("Pick a creature from the list.")).c_str(), WF::kBodyPx, NS::Dim(),
                        NS::kJustLeft, 0.f);
    body_ = pick_ ? NS::Spawn(L"VerticalBox", column) : nullptr;
    if (!body_) return false;
    WF::Face(pick_);
    NS::SetSlotPadding(NS::SlotOf(pick_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 10.f, kPanePadPx, 4.f);
    NS::AddVFill(column, body_, 0.f, NS::kFill, NS::kTop);
    title_ = NS::AddText(body_, L"", kNamePx, NS::Text(), NS::kJustLeft, 0.f);
    sentence_ = title_ ? NS::AddText(body_, L"", WF::kBodyPx, NS::Text(), NS::kJustLeft, 0.f) : nullptr;
    if (!sentence_) return false;
    WF::Face(title_);
    WF::Face(sentence_);
    U::SetAutoWrapText(sentence_, true);
    NS::SetSlotPadding(NS::SlotOf(title_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 10.f, kPanePadPx, 4.f);
    NS::SetSlotPadding(NS::SlotOf(sentence_), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 0.f, kPanePadPx, 8.f);
    RK::Rule(body_);
    void* const line = NS::Spawn(L"HorizontalBox", body_);
    button_ = line ? RK::AddButton(line, parts.buttonDonor, l10n::T("Spawn in front of me")) : nullptr;
    if (!button_) return false;
    NS::AddVFill(body_, line, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UVerticalBoxSlot_Padding, kPanePadPx, 12.f, 0.f, 12.f);
    built_ = WC::BindClicked(button_, &OnSpawnClicked);
    return built_;
}

void Creatures::Show() {
    Fill();
    list_.OnShown();
    ShowPicked();
}

void Creatures::Forget() {
    if (button_) WC::Unbind(button_);
    list_.Forget();
    rows_.clear();
    entries_.clear();
    picked_.clear();
    button_ = pick_ = body_ = title_ = sentence_ = nullptr;
    built_ = false;
}

}  // namespace

Tab& CreaturesTab() { return g_creatures; }

namespace creatures {

ui::native_row_list::List* DevList() { return g_creatures.BuiltList(); }
int DevRankOf(const std::string& name) { return g_creatures.Built() ? g_creatures.RankOf(name) : -1; }
std::string DevPicked() { return g_creatures.Picked(); }
void* DevSpawnButton() { return g_creatures.button_; }

}  // namespace creatures
}  // namespace ui::host_tools
