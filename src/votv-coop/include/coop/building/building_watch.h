// coop/building/building_watch.h -- the building lane's script-gate watches, installed and settled the one way.
//
// The lane watches Blueprint bodies of walls, posters and nails on both sides: the host marks a piece changed after a body ran,
// a client cancels the bodies that would change one. A name watch is live at its registration (ue_wrap/core/script_gate.h),
// so each set of rows is registered by Drive until the gate has taken every row. Game thread.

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
    bool                            registered = false;
};

// A set of rows. `who` names it on the line said for a row that is dead.
struct Set {
    Row*                            rows;
    size_t                          count;
    const char*                     who;
    bool                            settled = false;
};

// Registers the rows not registered yet; true once the gate has taken every row (each is live, or dead and said so). Per
// tick; a latched read after.
bool Drive(Set& set);

}  // namespace coop::building_watch
