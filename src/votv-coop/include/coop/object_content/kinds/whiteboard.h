// coop/object_content/kinds/whiteboard.h -- the whiteboard kind of the object-content lane: a board's picture is the same on
// every peer, judged by the host, and one writer holds a board at a time (a lane claim, `wb_<hash of the prop's key>`).
//
// The kind is five files: whiteboard.cpp (the adapter the lane calls), whiteboard_index.cpp (the boards of this world by
// their key), whiteboard_reach.cpp (who stands within reach of a board, by the host's published view), whiteboard_lane.cpp
// (the claim and the pen: what a pen-down, a pen-up and the host's end of a claim do) and whiteboard_detail.h (what those
// files share).

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstdint>
#include <functional>

namespace coop::object_content::whiteboard {

// The kind's number in the picture meta.
inline constexpr Kind kKind = 1;

// Once at boot, from the lane's Install: the adapter, the claim class `wb_`, the claim lane.
void Install();

// Each game tick, from the lane's Tick: the object-index listener and its seed, the boards whose key or resolution was not
// yet known, the watches on the board's own functions, the boards that died, and (host) the view of who stands near a board.
void Tick(uint64_t nowMs);

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

// The world the boards named is gone: the claims this lane held are dropped from its tables.
void OnWorldChange();

namespace drill {
// [dev] What the content drill reads of the boards: the drawing surface a key names (null when this peer has none), the key a
// surface is known by (false for a board with no prop key), the claim key string of a board key, and whether the host's
// published view puts `slot`'s player within reach of the board (the reach red not asked).
void* SurfaceOf(Key key);
bool KeyOf(void* surface, Key& out);
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap);
bool ParseClaimKey(const wchar_t* claimKey, Key& key);
bool InView(int slot, Key key);
}  // namespace drill

}  // namespace coop::object_content::whiteboard
