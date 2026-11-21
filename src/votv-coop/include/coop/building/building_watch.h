// coop/building/building_watch.h -- the building lane's script-gate watches, installed and settled the one way.
//
// The lane watches Blueprint bodies of walls, posters and nails on both sides: the host marks a piece changed after a body ran,
// a client cancels the bodies that would change one. A name watch resolves on the game thread once its class has loaded
// (ue_wrap/core/script_gate.h), and a class the world has not loaded yet answers later, so each set of rows is
// registered and its names resolved by Drive until every row has settled, live or dead. Game thread.

#pragma once

#include "ue_wrap/core/class_reask.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>

namespace coop::building_watch {

// One row of a set: the function, the tag its callbacks are told, and the callbacks (either may be null).
struct Row {
    const ue_wrap::facts::Function* fn;
    int                             tag;
    ue_wrap::script_gate::PreFn     pre;
    ue_wrap::script_gate::PostFn    post;
    bool                            registered = false;
};

// A set of rows with its own latch. `who` names it on the line said for a row that settled dead.
struct Set {
    Row*                            rows;
    size_t                          count;
    const char*                     who;
    ue_wrap::class_reask::Latch     latch;
    bool                            settled = false;
};

// Registers the rows not registered yet and, while the class set moves or a load window is open, resolves the names; true
// once every row has settled. Per tick; a latched read after.
bool Drive(Set& set);

}  // namespace coop::building_watch
