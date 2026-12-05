// coop/object_content/kinds/whiteboard.h -- the whiteboard kind of the object-content lane: a board's picture is the same on
// every peer, judged by the host, and one writer holds a board at a time (a lane claim, `wb_<hash of the prop's key>`).
//
// The kind is four files: whiteboard.cpp (the adapter the lane calls), whiteboard_index.cpp (the boards of this world by
// their key), whiteboard_lane.cpp (the claim and the pen: what a pen-down, a pen-up and the host's end of a claim do) and
// whiteboard_detail.h (what those files share).

#pragma once

#include "coop/object_content/content_adapter.h"

namespace coop::object_content::whiteboard {

// The kind's number in the picture meta.
inline constexpr Kind kKind = 1;

// Once at boot, from the lane's Install: the adapter, the claim class `wb_`, the claim lane.
void Install();

// Each game tick, from the lane's Tick: the object-index listener and its seed, the boards whose key or resolution was not
// yet known, the watches on the board's own functions, the boards that died.
void Tick();

// The world the boards named is gone: the claims this lane held are dropped from its tables.
void OnWorldChange();

}  // namespace coop::object_content::whiteboard
