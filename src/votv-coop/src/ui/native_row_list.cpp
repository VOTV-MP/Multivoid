// ui/native_row_list.cpp -- see ui/native_row_list.h.

#include "ui/native_row_list.h"

#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"    // WidgetIsHovered
#include "ue_wrap/engine/widget_values.h"

#define NOMINMAX
#include <windows.h>   // GetDoubleClickTime, GetTickCount64 -- the system's double click

#include <algorithm>
#include <cmath>

namespace ui::native_row_list {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

// The lists that are built. Never destroyed, so a static List destroyed at unload still finds it.
std::vector<List*>& Live() {
    static std::vector<List*>* const lists = new std::vector<List*>();
    return *lists;
}

void Unregister(List* list) {
    auto& lists = Live();
    lists.erase(std::remove(lists.begin(), lists.end(), list), lists.end());
}

// A refused bind is final: it is said once, by name, and no list asks again, so a screen that retries its build repeats no
// line and spawns no rows.
bool g_bindRefused = false;

bool Catch(void* widget, const wchar_t* property, WC::Handler handler) {
    if (WC::BindDelegate(widget, property, handler)) return true;
    g_bindRefused = true;
    UE_LOGE("native_row_list: the %ls bind was refused -- no windowed list is built from here on", property);
    return false;
}

}  // namespace

List::~List() { Unregister(this); }

// ---- the events -----------------------------------------------------------------------------------------------------

// widget_click hands a handler the widget alone, so the widget names its list. A list whose widgets died with their menu is
// passed over, so a widget built later at the same address is not answered by it.
List* List::Find(void* widget, int* entry) {
    if (!widget) return nullptr;
    for (List* list : Live()) {
        if (!list->life_.Alive()) continue;
        if (widget == list->scroll_) {
            if (entry) *entry = -1;
            return list;
        }
        for (size_t i = 0; i < list->entries_.size(); ++i) {
            if (list->entries_[i].btn != widget) continue;
            if (entry) *entry = static_cast<int>(i);
            return list;
        }
    }
    return nullptr;
}

void List::HandleClicked(void* widget, void* /*params*/) {
    int entry = -1;
    List* const list = Find(widget, &entry);
    if (!list || entry < 0) return;
    const int rank = list->entries_[static_cast<size_t>(entry)].rank;
    if (rank < 0) return;
    Owner* const owner = list->owner_;
    const std::string key = owner->KeyOf(rank);
    bool doubled = false;
    if (!key.empty()) {
        const uint64_t now = ::GetTickCount64();
        doubled = key == list->lastKey_ && now - list->lastClickMs_ <= ::GetDoubleClickTime();
        list->lastKey_ = doubled ? std::string() : key;
        list->lastClickMs_ = now;
    }
    owner->OnClick(rank, doubled);
}

void List::HandleHovered(void* widget, void* /*params*/) {
    if (List* const list = Find(widget, nullptr)) list->SetHover(widget, true);
}

void List::HandleUnhovered(void* widget, void* /*params*/) {
    if (List* const list = Find(widget, nullptr)) list->SetHover(widget, false);
}

void List::HandleScrolled(void* widget, void* params) {
    List* const list = Find(widget, nullptr);
    if (list && params && !list->ignoreScroll_) list->OnScrolled(*reinterpret_cast<const float*>(params));
}

// ---- building -------------------------------------------------------------------------------------------------------

bool List::Build(void* column, void* barDonor, const Spec& spec) {
    Forget();
    if (g_bindRefused || !spec.owner || spec.rowH <= 0.f || spec.listH <= 0.f || spec.headH < 0.f) return false;
    void* const listBox = NS::Spawn(L"SizeBox", column);
    void* const listOvl = listBox ? NS::Spawn(L"Overlay", listBox) : nullptr;
    void* const scroll = listOvl ? NS::SpawnScrollBox(listOvl, barDonor) : nullptr;
    void* const sizer = scroll ? NS::Spawn(L"SizeBox", scroll) : nullptr;
    void* const canvas = sizer ? NS::Spawn(L"CanvasPanel", sizer) : nullptr;
    if (!canvas) return false;
    U::SetScrollBoxAlwaysShowBar(scroll, true);
    if (void* s = U::AddChild(listOvl, scroll))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::SetContent(listBox, listOvl);
    U::SetSizeBoxHeight(listBox, spec.listH);
    NS::AddVFill(column, listBox, 0.f, NS::kFill, NS::kTop);
    U::SetContent(sizer, canvas);
    U::SetSizeBoxHeight(sizer, 1.f);
    U::AddChild(scroll, sizer);

    owner_ = spec.owner;
    heights_.rowH = spec.rowH;
    heights_.headH = spec.headH;
    listH_ = spec.listH;
    unpooled_ = spec.unpooled;
    ignoreScroll_ = spec.ignoreScroll;
    overlay_ = listOvl;
    scroll_ = scroll;
    sizer_ = sizer;
    canvas_ = canvas;
    sized_ = 1.f;
    life_.Set(scroll);
    base_ = static_cast<int>(std::ceil(listH_ / heights_.rowH)) + 2;
    entries_.reserve(static_cast<size_t>(unpooled_ ? 128 : base_));
    Live().push_back(this);
    if (!Grow(base_) || !Catch(scroll_, L"OnUserScrolled", &HandleScrolled)) {
        Forget();
        return false;
    }
    return true;
}

// Adds entries up to `want`, each collapsed with its events bound.
bool List::Grow(int want) {
    while (LiveEntries() < want) {
        void* const btn = NS::Spawn(L"Button", canvas_);
        if (!btn || !owner_->BuildEntry(LiveEntries(), btn)) return false;
        void* const slot = U::AddChild(canvas_, btn);
        if (!slot) return false;
        // Stretched across the canvas, at the offset and height a bind sets: anchors (0,0)-(1,0).
        const float anchors[4] = {0.f, 0.f, 1.f, 0.f};
        if (!U::CallOneValue(slot, L"CanvasPanelSlot", L"SetAnchors", anchors, sizeof(anchors))) return false;
        E::SetWidgetVisibility(btn, 1);
        Entry e;
        e.btn = btn;
        entries_.push_back(e);
        if (!Catch(btn, L"OnClicked", &HandleClicked) || !Catch(btn, L"OnHovered", &HandleHovered) ||
            !Catch(btn, L"OnUnhovered", &HandleUnhovered))
            return false;
    }
    return true;
}

void List::Forget() {
    for (const Entry& e : entries_) WC::Unbind(e.btn);
    if (scroll_) WC::Unbind(scroll_);
    Unregister(this);
    entries_.clear();
    heights_.heads.clear();
    owner_ = nullptr;
    overlay_ = scroll_ = sizer_ = canvas_ = hover_ = nullptr;
    life_.Reset();
    sized_ = -1.f;
    first_ = 0;
    lastKey_.clear();
    lastClickMs_ = 0;
}

// ---- the window ------------------------------------------------------------------------------------------------------

int List::Window(int count) const { return unpooled_ ? std::max(1, count) : base_; }

void List::Collapse(Entry& e) {
    if (e.btn == hover_) hover_ = nullptr;
    if (e.shown) E::SetWidgetVisibility(e.btn, 1);
    e.shown = false;
    e.rank = -1;
}

void List::PaintEntry(int entry) {
    const Entry& e = entries_[static_cast<size_t>(entry)];
    owner_->Paint(entry, e.rank, e.btn == hover_);
}

void List::BindEntry(int entry, int rank) {
    Entry& e = entries_[static_cast<size_t>(entry)];
    const bool newRow = e.rank != rank;   // it comes back from collapsed, or takes another row
    e.rank = rank;
    const float top = heights_.Top(rank);
    const float height = heights_.HeightOf(rank);
    if (e.top != top || e.height != height) {
        void* const slot = NS::SlotOf(e.btn);
        const float offsets[4] = {0.f, top, 0.f, height};
        if (slot && U::CallOneValue(slot, L"CanvasPanelSlot", L"SetOffsets", offsets, sizeof(offsets))) {
            e.top = top;
            e.height = height;
        }
    }
    if (!e.shown) {
        E::SetWidgetVisibility(e.btn, 0);
        e.shown = true;
    }
    owner_->Bind(entry, rank);
    // A widget Slate already reads as under the pointer raises no second OnHovered, and a collapse here dropped ours, so
    // the hover is taken back from the widget. A widget that has since left the pointer says so by its unhover.
    bool under = false;
    if (newRow && U::WidgetIsHovered(e.btn, under) && under) SetHover(e.btn, true);
    PaintEntry(entry);
}

// Binds every entry the window [first, first + window) needs, and collapses the ones left outside it. `all` rebinds an entry
// that already shows its row (the row's data changed), otherwise only the entries whose shown row moved.
void List::ApplyWindow(bool all) {
    const int count = owner_->Count();
    const int window = Window(count);
    for (Entry& e : entries_)
        if (e.rank != -1 && (e.rank < first_ || e.rank >= first_ + window || e.rank >= count)) Collapse(e);
    for (int rank = first_; rank < first_ + window && rank < count; ++rank) {
        const int entry = rank % LiveEntries();
        if (all || entries_[static_cast<size_t>(entry)].rank != rank) BindEntry(entry, rank);
    }
}

void List::Refresh() {
    if (!life_.Alive()) return;
    const int count = owner_->Count();
    if (unpooled_ && !Grow(std::max(count, base_))) {
        UE_LOGE("native_row_list: the unpooled list could not grow to %d entries", count);
        return;
    }
    heights_.heads.clear();
    if (heights_.headH > 0.f)
        for (int rank = 0; rank < count; ++rank)
            if (owner_->HasHead(rank)) heights_.heads.push_back(rank);
    const float content = std::max(1.f, heights_.Whole(count));
    if (content != sized_ && U::SetSizeBoxHeight(sizer_, content)) sized_ = content;
    float offset = 0.f;
    U::ScrollOffset(scroll_, offset);
    const float maxOffset = heights_.MaxOffset(count, listH_);
    if (offset > maxOffset || offset < 0.f) {
        offset = std::clamp(offset, 0.f, maxOffset);
        U::SetScrollOffset(scroll_, offset);
    }
    first_ = heights_.FirstAt(offset, count, listH_);
    ApplyWindow(true);
}

void List::OnScrolled(float offset) {
    if (!life_.Alive()) return;
    const int first = heights_.FirstAt(offset, owner_->Count(), listH_);
    if (first == first_) return;
    first_ = first;
    ApplyWindow(false);
}

bool List::DevScrollTo(float offset) {
    if (!life_.Alive()) return false;
    const int before = first_;
    U::SetScrollOffset(scroll_, offset);
    OnScrolled(offset);
    return first_ != before;
}

bool List::ScrollToRank(int rank) {
    if (!life_.Alive()) return false;
    const int count = owner_->Count();
    float offset = 0.f;
    if (rank < 0 || rank >= count || !U::ScrollOffset(scroll_, offset)) return false;
    offset = std::clamp(offset, 0.f, heights_.MaxOffset(count, listH_));
    const float top = heights_.Top(rank);
    const float height = heights_.HeightOf(rank);
    float target = offset;
    if (top < offset) target = top;
    else if (top + height > offset + listH_) target = top + height - listH_;
    if (target != offset) {
        // Setting the offset raises no OnUserScrolled, so the window follows here.
        if (!U::SetScrollOffset(scroll_, target)) return false;
        OnScrolled(target);
    }
    return true;
}

// ---- rows -----------------------------------------------------------------------------------------------------------

void List::RebindRank(int rank) {
    if (!life_.Alive() || rank < 0 || entries_.empty()) return;
    const int entry = rank % LiveEntries();
    if (entries_[static_cast<size_t>(entry)].rank == rank) BindEntry(entry, rank);
}

void List::RepaintAll() {
    if (!life_.Alive()) return;
    for (int i = 0; i < LiveEntries(); ++i)
        if (entries_[static_cast<size_t>(i)].rank != -1) PaintEntry(i);
}

void List::OnShown() {
    hover_ = nullptr;   // a stale one would read as a pointer that is no longer there
    lastKey_.clear();
}

void List::SetHover(void* button, bool on) {
    void* const before = hover_;
    // An unhover clears the hover only while it is still that button's: the next button's hover may have come first.
    hover_ = on ? button : (hover_ == button ? nullptr : hover_);
    if (hover_ == before) return;
    for (int i = 0; i < LiveEntries(); ++i) {
        const Entry& e = entries_[static_cast<size_t>(i)];
        if (e.rank != -1 && (e.btn == before || e.btn == hover_)) PaintEntry(i);
    }
}

void* List::ButtonOfRank(int rank) const {
    if (!life_.Alive() || rank < 0 || entries_.empty()) return nullptr;
    const Entry& e = entries_[static_cast<size_t>(rank) % entries_.size()];
    return e.rank == rank ? e.btn : nullptr;
}

int List::RankOfButton(void* button) const {
    if (!button || !life_.Alive()) return -1;
    for (const Entry& e : entries_)
        if (e.btn == button) return e.rank;
    return -1;
}

}  // namespace ui::native_row_list
