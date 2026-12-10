// coop/object_content/kinds/whiteboard_detail.h -- what the whiteboard kind's files share (see
// coop/object_content/kinds/whiteboard.h): the boards by key, and the pen's claim state. Private to
// coop/object_content/kinds. Game thread unless a member says otherwise.

#pragma once

#include "coop/object_content/content_adapter.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace coop::object_content::whiteboard::impl {

// The claim key is "wb_" and the 16 hex digits of the prop key's hash (ue_wrap::device_screen::PropKey): 19 characters.
inline constexpr size_t kClaimKeyCap = 24;
// How far from a board a client's player may be to claim it or draw on it: 8 m, the replaced sync's own reach.
inline constexpr float kReachCm = 800.f;
// The framing a PNG adds to its rows: signature, IHDR, IEND and the chunk headers.
inline constexpr uint32_t kFramingBytes = 1024;

// ---- whiteboard_index: the boards of this world by their key ----

// The listener on the object index and its seed, the watches' names, and the boards whose key or resolution was not yet known.
void IndexTick();
// makeRT ran on `surface`: its resolution is now readable.
void NoteMadeRt(void* surface);
// The key of the board `surface` is the drawing surface of: false for a board with no prop key (it is not synced), or one not
// indexed.
bool KeyOfSurface(void* surface, Key& out);
// The board's drawing surface, or null when none is live under that key. A miss re-reads the boards still unresolved.
void* SurfaceOfKey(Key key);
// Any thread: the facts a board published (its resolution and the bound on its picture).
bool FactsOf(Key key, ObjectFacts& out);
// Whether `cls` is the class of a board or of its surface.
bool OwnsClass(void* cls);
// The key of a board that died since the last call, for the lane to drop its driver; false when none.
bool TakeGone(Key& out);

// The prop actor of every published board, with its key. Game thread.
void PublishedProps(std::vector<std::pair<Key, void*>>& out);

// The claim key string of a board key and back.
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap);
bool ParseClaimKey(const wchar_t* claimKey, Key& key);

// ---- whiteboard_reach: who stands near a board (the host's published view) ----

// Whether a player at `body` is within kReachCm of a board at `board`; a place the view does not hold (null) is out of reach.
bool WithinReach(const ue_wrap::FVector* body, const ue_wrap::FVector* board);
// HOST, each tick: the view of where each client's player and each board stand, read again every 250 ms while a client is in
// the world, and at the next tick after a board becomes known.
void ReachTick(uint64_t nowMs);
void NoteReachStale();
// Any thread: whether `slot`'s player, in the host's view, is within reach of the board `key` names. The host's own slot always
// is; a player or board the view does not hold is not. The drill's red (content_reach_off) makes it true for every client.
bool Reaches(int slot, Key key);
// The same judgement of the view alone, the red not asked: what the drill waits on to know the lane's view has caught up.
bool ViewReaches(int slot, Key key);
// The pure cases of the above, for the lane's boot selftest.
void ReachSelfTest(const std::function<void(bool, const char*)>& check);

// ---- whiteboard_lane: the claim and the pen ----

// Once at boot: the claim lane.
void InstallLane();
// Game thread each tick: the watches on initDraw and makeRT, taken once the script gate takes them.
void LaneTick();
// A key died, the world changed: the lane's state for it goes, with no engine call.
void DropBoard(Key key);
void ForgetAll();
// The send of this peer's picture of `key` reached its end (the Hooks::onSendEnd of the adapter).
void OnSendEnd(Key key, bool applied);
// The capture of `surface` ran for a send to the host: the ink so far is covered.
void NoteCaptured(void* surface);

}  // namespace coop::object_content::whiteboard::impl
