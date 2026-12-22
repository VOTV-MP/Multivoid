// ui/native_row_list.h -- one windowed list of equal rows for the native screens. A ScrollBox holds one SizeBox of
// `rows x rowH` over a CanvasPanel; on it stand the entries (the rows that fit the list plus 2), each a Button at
// `rank x rowH`, so a thousand rows cost the widgets of a screenful. An entry is bound to the row it shows: the row of
// rank r is entry r % entries, so a scroll step rebinds only the entries whose row changed.
//
// The list owns the scroll box with the game's bar, the sizer, the canvas, the entries, their events, the hover, the
// double click and the scroll position. Its owner builds an entry's widgets and says what a row holds and how it looks.
// Several lists may be alive at once: an event is mapped to its list by the widget that raised it. Widgets die with their
// menu, so the owner calls Forget then. Game thread only.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::native_row_list {

// What a list asks of the screen that uses it. `entry` is one of the list's widgets, `rank` the row's place in the list.
class Owner {
public:
    virtual int Count() = 0;
    // The entry's widgets, as the one child of `btn`, which the owner makes flat (umg::WrapFlat). Entries are built in
    // order from 0, again after a Forget. False when a widget did not spawn.
    virtual bool BuildEntry(int entry, void* btn) = 0;
    // The entry now shows row `rank`: its data, writing only what moved. Paint follows.
    virtual void Bind(int entry, int rank) = 0;
    virtual void Paint(int entry, int rank, bool hovered) = 0;
    // The row's identity, asked at a click, so a double click survives a re-order. Empty: no double click.
    virtual std::string KeyOf(int rank) = 0;
    // The list touches nothing after this call, so the owner may Forget it here.
    virtual void OnClick(int rank, bool doubled) = 0;

protected:
    ~Owner() = default;
};

struct Spec {
    float  rowH = 0.f;
    float  listH = 0.f;       // the list's height: entries = ceil(listH / rowH) + 2
    Owner* owner = nullptr;
};

class List {
public:
    List() = default;
    ~List();
    List(const List&) = delete;
    List& operator=(const List&) = delete;

    // Builds the list into `column`, a VerticalBox: a `listH` high box, the scroll box wearing the game's bar (cloned from
    // `barDonor`), the sizer, the canvas and the entries, every one collapsed, with their click, hover, unhover and the
    // box's scroll bound. False, the list left forgotten, when a widget did not spawn or a bind was refused; a refused bind
    // is final, and every later Build answers false at once.
    bool Build(void* column, void* barDonor, const Spec& spec);
    // The widgets died with their menu: drops every pointer and the event rows. Idempotent.
    void Forget();
    bool Built() const { return life_.Alive(); }
    // The scroll box the rows live in, and the overlay it fills, where a screen puts a sentence over the list; null before
    // Build and once the widgets are dead. The verbs below do nothing on a dead list.
    void* Scroll() const { return life_.Get(); }
    void* Overlay() const { return life_.Alive() ? overlay_ : nullptr; }

    // The rows' count or order changed: the sizer takes `count x rowH`, the scroll offset clamps, and every entry in the
    // window is rebound.
    void Refresh();
    // One row changed in place: rebinds the entry showing `rank`, if it is in the window.
    void RebindRank(int rank);
    // What the rows look like changed (a pick moved): paints every shown entry.
    void RepaintAll();
    // Brings row `rank` whole into view; the list moves only when it is not. False when there is no such row.
    bool ScrollToRank(int rank);
    // The screen is being presented: forgets where the pointer was and the last click.
    void OnShown();

    // The button of the entry showing `rank`, null outside the window; the rank a button shows now, -1 for any other
    // widget and for a collapsed entry; the rank under the pointer, -1 for none; the window's first rank; how many entry
    // widgets exist.
    void* ButtonOfRank(int rank) const;
    int   RankOfButton(void* button) const;
    int   HoveredRank() const { return RankOfButton(hover_); }
    int   FirstRank() const { return first_; }
    int   LiveEntries() const { return static_cast<int>(entries_.size()); }

    // [dev] The unpooled red arm: every row is given its own entry instead of the window's few, so the count of live
    // entries reads the rows', which is what a drill's structural check must catch. Set before Build.
    void DevSetUnpooled(bool on) { unpooled_ = on; }
    // [dev] The list scrolled as a wheel step does: the box's offset set and the window rebound. True when the window moved.
    bool DevScrollTo(float offset);
    // [dev] The scroll red arm: the box's OnUserScrolled is caught and dropped, so a wheel moves the box and not the rows,
    // which is what a rows-follow check must catch. Set before Build.
    void DevIgnoreScrollEvent(bool on) { ignoreScroll_ = on; }

private:
    struct Entry {
        void* btn = nullptr;
        int   rank = -1;      // the row it shows, -1 while collapsed
        int   placed = -1;    // the rank its canvas offsets were written for
        bool  shown = false;
    };

    // The list and entry that own `widget` (entry -1 for the scroll box), among the live lists.
    static List* Find(void* widget, int* entry);
    static void HandleClicked(void* widget, void* params);
    static void HandleHovered(void* widget, void* params);
    static void HandleUnhovered(void* widget, void* params);
    static void HandleScrolled(void* widget, void* params);

    bool  Grow(int want);
    int   Window(int count) const;
    float MaxOffset(int count) const;
    int   FirstAt(float offset, int count) const;
    void  ApplyWindow(bool all);
    void  BindEntry(int entry, int rank);
    void  Collapse(Entry& e);
    void  PaintEntry(int entry);
    void  SetHover(void* button, bool on);
    void  OnScrolled(float offset);

    Owner*                owner_ = nullptr;
    void*                 overlay_ = nullptr;
    void*                 scroll_ = nullptr;
    void*                 sizer_ = nullptr;
    void*                 canvas_ = nullptr;
    ue_wrap::CachedObjRef life_;      // the scroll box: a list whose widgets died answers no event
    std::vector<Entry>    entries_;
    void*                 hover_ = nullptr;   // the button under the pointer; its row is read from what it shows now
    float                 rowH_ = 0.f;
    float                 listH_ = 0.f;
    float                 sized_ = -1.f;      // the height last written to the sizer
    int                   base_ = 0;          // entries of the window
    int                   first_ = 0;
    std::string           lastKey_;
    uint64_t              lastClickMs_ = 0;
    bool                  unpooled_ = false;
    bool                  ignoreScroll_ = false;
};

}  // namespace ui::native_row_list
