// ui/host_tools/host_tools_item_list.cpp -- see ui/host_tools/host_tools_item_list.h.

#include "ui/host_tools/host_tools_item_list.h"

#include "coop/cheats/cheat_run.h"
#include "coop/cheats/item_catalog.h"
#include "coop/dev/dev_gate.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <utility>

namespace ui::host_tools {
namespace {

namespace CH = coop::cheats;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace TF = ui::native_text_field;
namespace U  = ue_wrap::umg;
namespace WF = ui::native_window_frame;

constexpr float kRowH = 26.f;
constexpr float kListH = 612.f;          // what the two-pane body leaves under the strip and the search box
constexpr float kSearchW = 520.f, kSearchH = 30.f;
constexpr int kSearchMax = 64;
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;

std::wstring Wide(const std::string& s) { return coop::text::FromUtf8Lossy(s.data(), s.size()); }

// The one list of this file: a field's change carries the context it was given.
void OnSearchChanged(void* list) { static_cast<ItemList*>(list)->SearchChanged(); }

}  // namespace

bool ItemList::Build(void* head, void* column, void* barDonor, PickedFn picked) {
    onPicked_ = picked;
    void* const line = NS::Spawn(L"HorizontalBox", head);
    if (!line) return false;
    NS::AddVFill(head, line, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(NS::SlotOf(line), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 6.f);
    search_ = TF::Create(line, Wide(l10n::T("Search items...")).c_str(), kSearchMax, kSearchW);
    if (!search_) return false;
    U::SetSizeBoxHeight(TF::Box(search_), kSearchH);
    TF::SetOnChange(search_, &OnSearchChanged, this);

    ui::native_row_list::Spec spec;
    spec.rowH = kRowH;
    spec.listH = kListH;
    spec.owner = this;
    if (!list_.Build(column, barDonor, spec)) return false;
    loading_ = NS::AddText(list_.Overlay(), Wide(l10n::T("The game's item list is still loading...")).c_str(), WF::kBodyPx,
                           NS::Dim(), NS::kJustCenter, 0.f);
    if (!loading_) return false;
    WF::Face(loading_);
    U::SetAutoWrapText(loading_, true);
    U::SetSlotAlign(NS::SlotOf(loading_), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
    return true;
}

// A player's list leaves out what the host's judge refuses (an explosive).
void ItemList::Load() {
    auto names = CH::item_catalog::Names();
    if (loaded_ && names == names_) return;
    loaded_ = true;
    names_ = std::move(names);
    const bool authority = coop::dev_gate::Allowed();
    offered_.clear();
    if (names_) {
        for (size_t i = 0; i < names_->size(); ++i)
            if (authority || CH::ItemOpenToPlayers((*names_)[i])) offered_.push_back(static_cast<int>(i));
        char hint[96];
        if (l10n::Fmt(hint, sizeof(hint), l10n::T("Search %d items"), static_cast<int>(offered_.size())) >= 0)
            TF::SetHint(search_, hint);
    }
    E::SetWidgetVisibility(loading_, names_ ? kCollapsed : kHitTestInvisible);
    Filter();
}

void ItemList::Filter() {
    index_.clear();
    if (names_)
        for (const int i : offered_)
            if (list_entry::ContainsNoCase((*names_)[static_cast<size_t>(i)].c_str(), filter_)) index_.push_back(i);
    list_.Refresh();
}

void ItemList::SearchChanged() {
    const std::string& text = TF::Text(search_);
    if (text == filter_) return;
    filter_ = text;
    Filter();
    list_.ScrollToRank(0);
}

void* ItemList::DevSearchBox() const { return TF::Box(search_); }
bool ItemList::DevSearchFocused() const { return TF::Focused(search_); }

void ItemList::Blur() { TF::Blur(search_); }

void ItemList::Forget() {
    TF::Release(search_);
    search_ = nullptr;
    list_.Forget();
    loading_ = nullptr;
    onPicked_ = nullptr;
    entries_.clear();
    names_.reset();
    offered_.clear();
    index_.clear();
    filter_.clear();
    picked_.clear();
    loaded_ = false;
}

std::string ItemList::NameAt(int rank) const {
    if (!names_ || rank < 0 || rank >= static_cast<int>(index_.size())) return std::string();
    return (*names_)[static_cast<size_t>(index_[static_cast<size_t>(rank)])];
}

bool ItemList::BuildEntry(int entry, void* btn) {
    if (entry == 0) entries_.clear();
    Entry e;
    if (!list_entry::Build(btn, false, false, e.widgets)) return false;
    entries_.push_back(e);
    return true;
}

void ItemList::Bind(int entry, int rank) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    std::string name = NameAt(rank);
    if (name == e.name) return;
    e.name = std::move(name);
    E::SetWidgetText(e.widgets.name, Wide(e.name).c_str());
}

void ItemList::Paint(int entry, int rank, bool hovered) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const int look = NameAt(rank) == picked_ ? 2 : (hovered ? 1 : 0);
    if (look == e.look) return;
    e.look = look;
    list_entry::Paint(e.widgets, look == 2 ? list_entry::Look::Picked
                                           : look == 1 ? list_entry::Look::Hovered : list_entry::Look::Plain);
}

void ItemList::OnClick(int rank, bool doubled) {
    std::string name = NameAt(rank);
    if (name.empty()) return;
    if (name != picked_) {
        picked_ = std::move(name);
        list_.RepaintAll();
    }
    if (onPicked_) onPicked_(doubled);
}

}  // namespace ui::host_tools
