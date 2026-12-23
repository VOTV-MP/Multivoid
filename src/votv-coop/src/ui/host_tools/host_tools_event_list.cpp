// ui/host_tools/host_tools_event_list.cpp -- see ui/host_tools/host_tools_event_list.h.

#include "ui/host_tools/host_tools_event_list.h"

#include "coop/cheats/cheat_run.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>

namespace ui::host_tools {
namespace {

namespace CH = coop::cheats;
namespace E  = ue_wrap::engine;
namespace ET = coop::dev::event_trigger;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace TF = ui::native_text_field;
namespace U  = ue_wrap::umg;

constexpr float kRowH = 26.f;
constexpr float kListH = 612.f;   // what the two-pane body leaves under the strip and the search box
constexpr float kSearchW = 520.f, kSearchH = 30.f;
constexpr int kSearchMax = 64;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

// The one list of this file: a field's change carries the context it was given.
void OnSearchChanged(void* list) { static_cast<EventList*>(list)->SearchChanged(); }

// The day as the game shows it, one more than the save's.
std::string DayText(int dayZ) {
    if (dayZ < 0) return l10n::T("any day");
    char buf[64];
    if (l10n::Fmt(buf, sizeof(buf), l10n::T("day %d"), dayZ + 1) < 0) return std::string();
    return buf;
}

}  // namespace

bool EventList::Build(void* head, void* column, void* barDonor, PickedFn picked) {
    onPicked_ = picked;
    void* const line = NS::Spawn(L"HorizontalBox", head);
    if (!line) return false;
    NS::AddVFill(head, line, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);
    search_ = TF::Create(line, Wide(l10n::T("Search events: name, category, time")).c_str(), kSearchMax, kSearchW);
    if (!search_) return false;
    U::SetSizeBoxHeight(TF::Box(search_), kSearchH);
    TF::SetOnChange(search_, &OnSearchChanged, this);

    ui::native_row_list::Spec spec;
    spec.rowH = kRowH;
    spec.listH = kListH;
    spec.owner = this;
    return list_.Build(column, barDonor, spec);
}

void EventList::Load(bool authority) {
    authority_ = authority;
    Filter();
}

// A search shows every row that answers it, folded kind or not.
bool EventList::Folded(ET::Category kind) const {
    return filter_.empty() && folded_[static_cast<size_t>(kind)];
}

// The table stands by kind, so a header goes before the first row of each kind that has one to show.
void EventList::Filter() {
    rows_.clear();
    ET::Category last = ET::Category::COUNT;
    for (const ET::EventInfo& ev : ET::Events()) {
        if (!authority_ && !CH::OpenToPlayers(ev)) continue;
        if (!list_entry::ContainsNoCase(ev.name, filter_) &&
            !list_entry::ContainsNoCase(l10n::T(ET::CategoryName(ev.cat)), filter_) &&
            !list_entry::ContainsNoCase(ev.time, filter_) && !list_entry::ContainsNoCase(l10n::T(ev.what), filter_))
            continue;
        if (ev.cat != last) {
            last = ev.cat;
            rows_.push_back({nullptr, ev.cat});
        }
        if (!Folded(ev.cat)) rows_.push_back({&ev, ev.cat});
    }
    list_.Refresh();
}

void EventList::SearchChanged() {
    const std::string& text = TF::Text(search_);
    if (text == filter_) return;
    filter_ = text;
    Filter();
    list_.ScrollToRank(0);
}

void EventList::Shown() {
    list_.OnShown();
    if (onPicked_) onPicked_(picked_);
}

void EventList::Blur() { TF::Blur(search_); }

void EventList::Forget() {
    TF::Release(search_);
    search_ = nullptr;
    list_.Forget();
    onPicked_ = nullptr;
    picked_ = nullptr;
    rows_.clear();
    entries_.clear();
    folded_.fill(false);
    filter_.clear();
    authority_ = false;
}

int EventList::RankOf(const char* name) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].event && std::string(rows_[i].event->name) == name) return static_cast<int>(i);
    return -1;
}

bool EventList::BuildEntry(int entry, void* btn) {
    if (entry == 0) entries_.clear();
    Entry e;
    if (!list_entry::Build(btn, true, true, e.widgets)) return false;
    entries_.push_back(e);
    return true;
}

void EventList::Bind(int entry, int rank) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const Row row = rows_[static_cast<size_t>(rank)];
    const int sign = row.event ? -1 : (Folded(row.kind) ? 1 : 0);
    if (row.event == e.row.event && row.kind == e.row.kind && sign == e.sign) return;
    e.row = row;
    e.sign = sign;
    list_entry::ShowHeader(e.widgets, !row.event);
    if (!row.event) {
        E::SetWidgetText(e.widgets.head,
                         Wide(std::string(sign == 1 ? "+ " : "- ") + l10n::T(ET::CategoryName(row.kind))).c_str());
        E::SetWidgetText(e.widgets.side, L"");
        return;
    }
    E::SetWidgetText(e.widgets.name, Wide(row.event->name).c_str());
    E::SetWidgetText(e.widgets.side, Wide(DayText(row.event->dayZ)).c_str());
}

void EventList::Paint(int entry, int rank, bool hovered) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const Row& row = rows_[static_cast<size_t>(rank)];
    const list_entry::Look look =
        !row.event ? (hovered ? list_entry::Look::HeaderHovered : list_entry::Look::Header)
        : row.event == picked_ ? list_entry::Look::Picked
        : hovered ? list_entry::Look::Hovered : list_entry::Look::Plain;
    if (static_cast<int>(look) == e.look) return;
    e.look = static_cast<int>(look);
    list_entry::Paint(e.widgets, look);
}

// A header has no key: a double click on it is two folds.
std::string EventList::KeyOf(int rank) {
    const Row& row = rows_[static_cast<size_t>(rank)];
    return row.event ? std::string(row.event->name) : std::string();
}

void EventList::OnClick(int rank, bool) {
    if (rank < 0 || rank >= Count()) return;
    const Row row = rows_[static_cast<size_t>(rank)];
    if (!row.event) {
        if (!filter_.empty()) return;   // a search shows every kind unfolded, so there is nothing to fold
        bool& folded = folded_[static_cast<size_t>(row.kind)];
        folded = !folded;
        Filter();
        return;
    }
    if (row.event != picked_) {
        picked_ = row.event;
        list_.RepaintAll();
    }
    if (onPicked_) onPicked_(picked_);
}

}  // namespace ui::host_tools
