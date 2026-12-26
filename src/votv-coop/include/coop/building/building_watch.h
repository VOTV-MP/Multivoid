// coop/building/building_watch.h -- the building lane's script-gate watches, installed and settled the one way.
//
// The lane watches Blueprint bodies of walls, posters, rugs and nails on both sides: the host marks a piece changed after a body ran,
// a client cancels the bodies that would change one. A name watch settles at its registration and a refusal is final
// (ue_wrap/core/script_gate.h), so each set of rows is registered once by Register. Game thread.

#pragma once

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
};

// A set of rows. `who` names it on the lines said for the set.
struct Set {
    Row*                            rows;
    size_t                          count;
    const char*                     who;
    bool                            tried = false;
};

// Registers every row of the set once and says the outcome once; a call after the first does nothing.
void Register(Set& set);

}  // namespace coop::building_watch
