// coop/items/item_tables.h -- items of our own in the game's two item tables: a row of `list_props`, a byte copy of a game item's
// row with our name, mesh and words, and a row of the shop's `list_store` that sells it. The game then saves, stacks, sells and
// draws the item as its own, and every lane that carries an item carries it by its name. The rows are added at the first frames of
// the process on every peer, before a world reads the tables; what an item does is its own file's (coop/items/walkie_rows,
// coop/items/signal_module). Game thread.

#pragma once

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>

namespace coop::item_tables {

struct Tables {
    void* props = nullptr;
    void* store = nullptr;
};

// Both tables, loaded and rooted for the process. False while either is not up yet: ask again.
bool Open(Tables& out);

// An asset of our own paks by its name (assets/paks), or null without the pak.
void* LoadOurs(const wchar_t* asset);

struct PropRow {
    const wchar_t* name;
    const wchar_t* source;        // the game's row it is a copy of: the class, the category, the mass
    const wchar_t* mesh;          // ours, by LoadOurs
    const char*    title;         // msgids
    const char*    about;
    bool           listed;        // shown to the player in the lists of items
    float          volume = 1.f;  // of the mesh's box, in an inventory
};

// The row in list_props. False when the table does not take it. A mesh that is not there leaves the source's and an error in the
// log; `mesh` then stays empty.
bool AddProp(const Tables& t, const PropRow& row, ue_wrap::GcPin& mesh);
// The row in list_store: the TV remote's place in the shop, sold as the class of the row's source.
bool AddStore(const Tables& t, const PropRow& row, int32_t price);
// The row's words again, in the language now chosen.
bool WriteTexts(const Tables& t, const PropRow& row);

ue_wrap::reflection::FName Name(const wchar_t* s);

}  // namespace coop::item_tables
