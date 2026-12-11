// ui/f1_search.h -- the F1 menu's settings search: a box at the top of the nav column that finds a control by the
// words a player would use for it.

// THE INDEX. Each pane declares what a player may look for as a small static table beside its render function and
// registers it once, at static initialisation, with a `static const Registrar` -- the shape coop/props/prop_act_families
// uses for its entries. No file lists every control: a pane that gains one adds a row to its own table, and the
// menu's tree is never read for it. A pane whose controls already live in a table of their own (the server settings, one
// row of the registry each) registers a Source that writes its entries from that table instead, so no second copy of a
// label can drift from the first.

// THE MATCH. Every word of the query, ASCII case-insensitive, must be found in at least one of: the TRANSLATED label,
// the TRANSLATED help, the English label, the English help and the entry's keywords. A player typing in their own
// language or in English finds the same entry. The keywords are search data, not interface text: English words kept
// in the tables, never marked for translation and never in the template. A translation pack changes what a label and a
// help say, so a player in another language is found by their own label and help and by these English words; adding
// keywords of their own is a pack's decision (a context of its own), not this layer's.

// THE COST. Nothing runs while the box is empty. With text, the filter runs when the text, the entries or the set of
// panes the viewer is offered changes, and its rows are cached for the frames between; a frame with no change draws
// the cached rows. Render thread only.

// THE LANDING. A click on a result selects its pane (dev_menu::RequestSelect) and arms its anchor. The pane calls
// Anchor("id") right after the control it declared with that id; when that anchor is armed the call scrolls the pane to
// the control and flashes it for about a second. Nothing armed: one load and a return.

#pragma once

#include "ui/dev_menu.h"

#include <cstddef>
#include <vector>

namespace ui::f1_search {

// One thing a player may look for. Every pointer is a literal or a static: the table is read, never copied.
struct Entry {
    const char* cat;       // the category as the tree names it, in English
    const char* sub;       // the sub as the tree names it, in English
    const char* anchor;    // the id the pane passes to Anchor, or null when the pane alone is the answer
    const char* label;     // the control's name: an English msgid (L10N_MARK), or a plain name that is never translated
    const char* help;      // the control's help line, an English msgid (L10N_MARK), or null
    const char* keywords;  // English words a player would type for it, space separated, or null
    const char* ctx = nullptr;   // the label's message context, when the pane looks it up with one
};

// An entry list written by code: appends to `out`. Called once, when the first search runs.
using Source = void (*)(std::vector<Entry>& out);

// Registers a pane's entries at static initialisation. `asCat` files the same table under another category: a pane the
// tree offers under two categories (Items, under Host tools and under Player tools) is written once.
class Registrar {
public:
    Registrar(const Entry* table, size_t count);
    Registrar(const Entry* table, size_t count, const char* asCat);
    explicit Registrar(Source source);
    template <size_t N>
    explicit Registrar(const Entry (&table)[N]) : Registrar(table, N) {}
    template <size_t N>
    Registrar(const Entry (&table)[N], const char* asCat) : Registrar(table, N, asCat) {}
};

// ---- the menu ---------------------------------------------------------------------------------------------------

// The search box, at the cursor, the width of the column. Returns true while it holds text, which is when the menu
// draws DrawResults in place of the nav tree. Render thread, inside the frame.
bool DrawBox();

// The result rows, one per entry: `Category > Sub: Label`. Only the panes in `offered` are listed. A click selects the
// pane and arms the anchor. `generation` changes whenever `offered` does.
void DrawResults(const std::vector<ui::dev_menu::PaneRef>& offered, unsigned generation);

// What a pane calls right after the control it declared as `id`. Cheap when nothing is armed.
void Anchor(const char* id);

// The menu, once a frame after the content pane: `drawnCat`/`drawnSub` are the pane just drawn (null for none). Ends a
// flash that has run its course and an arm whose pane drew without calling Anchor.
void EndFrame(const char* drawnCat, const char* drawnSub);

// A manual choice in the nav tree drops an armed anchor: it belonged to a result that was not taken.
void Cancel();

// ---- for the drill (coop/dev/f1_search_drill) -------------------------------------------------------------------

// Writes `text` into the box's own buffer, as typing would; the next DrawBox finds it changed and the filter runs.
void Type(const char* text);

// The filter has run for exactly `text` as typed, over the entries and the offered panes now in force.
bool ResultsFor(const char* text);

// Whether the current results hold an entry of this sub with this anchor; its category (English) in `cat` when found.
bool HasResult(const char* sub, const char* anchor, const char** cat);

// The click on that result: the same call a mouse click on its row makes. False when the results hold none.
bool Click(const char* sub, const char* anchor);

// What the armed anchor has done since the last click. `done`: the flash ran its course; `missed`: the pane was drawn
// and never called Anchor with that id.
struct AnchorReport {
    bool drawn = false;
    bool flashed = false;
    bool inView = false;
    bool done = false;
    bool missed = false;
};
AnchorReport Report();

// The entry (any category) whose sub and anchor these are leaves the index, for the drill's red arm.
bool DropEntry(const char* sub, const char* anchor);

}  // namespace ui::f1_search
