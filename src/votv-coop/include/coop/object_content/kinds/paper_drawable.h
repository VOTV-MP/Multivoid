// coop/object_content/kinds/paper_drawable.h -- the drawable paper's kind of the object-content lane: a paper's drawing is the
// same on every peer, judged by the host, and one writer holds a paper while it draws (the lane claim `draw_<hash of the
// prop's key>`, which the interface driver takes at the screen's opening and this kind's lane keeps past its closing).
//
// A paper (`prop_paper_drawable_C`) keeps its drawing in a 210 x 128 render target `rt`. The game's own `ui_paperDraw_C::quit`
// is the event that ends a drawing: the lane's script-gate watch on it (and the forced exits, which never run it) captures
// `rt` and sends it, the host judges and applies it, and every other peer gets the host's re-encode.
//
// The kind is five files: paper_drawable.cpp (the adapter the lane calls and the claim rule), paper_drawable_index.cpp (the
// papers of this world by their key, and the wake of a copy held for one), paper_drawable_lane.cpp (the claim, the close and
// the baseline), paper_drawable_reach.cpp (who stands within reach of a paper) and paper_drawable_detail.h (what they share).

#pragma once

// THE ADAPTER'S MEMBERS (each is set, or null with its reason), the first half:
//   kind, name, directions   2, "paper", both ways: a client sends its drawing, the host sends its copy.
//   facts                    SET: the constant 210 x 128 and its PNG bound, for any key, on every role and thread; no table.
//   reaches                  SET (HoldsClaim): the admit refuses a client that does not hold the paper's `draw_` claim in the host's
//                            table (a mutex-guarded read); the reach itself is judged on the game thread, in mayWrite and in the
//                            claim's validate, from the paper's own location, which the net thread cannot read.
//   admit                    null: no stream answers an ask of this peer's; every stream is held by its bound and direction.
//   format                   SET: the PNG walk (formats::WalkPng) under the constant facts.
//   resolve                  SET: the paper by its key, the class checked, and only once its BeginPlay draw is behind it.
//   mayWrite                 SET: the claim's holder and, for a client, 800 cm 3-D from its puppet to the paper.
//   judge                    SET: the paper is live and the stream was admitted under the paper's size (kind and size only).
//   ownsClass                SET: the paper class (a birth of it may let a parked copy apply).

#include "coop/object_content/content_adapter.h"

#include <cstdint>
#include <functional>

// THE ADAPTER'S MEMBERS, the second half:
//   canvasOpen               SET: this peer's paper screen is open on that paper.
//   capture                  SET: `rt` as the game's own LowEntry PNG encode, the render thread flushed first.
//   apply                    SET: the PNG drawn onto `rt` (made by the paper's own setRt when absent), the blend the game's own
//                            redraw of a saved drawing uses (Masked).
//   claimKeyOf, parseClaimKey  SET: `draw_` and the 16 hex digits of the key; the kind is announced (host numbers revisions).
//   hooks.onSendEnd          SET: the lane's drop of its claim once the picture's end is reached.
//   hooks.unchangedSinceOpen SET: the capture equals the paper as its screen opened, so a read with no stroke sends nothing.
//   hooks.onStreamFailed     null: no ask to end.
// The kind's Tick holds the index's wake and the lane's baseline latch; OnWorldChange clears the index and the lane.

namespace coop::object_content::paper_drawable {

// WHERE THE KIND DEPARTS FROM ITS BUILD SHEET (each the builder's choice, to be ratified in the sheet):
//   - A per-kind paper index (paper_drawable_index.cpp) where the sheet says "no index": the wire key is a 64-bit hash of the prop's
//     key string (device_screen::PropKey), which cannot be turned back into the string prop_key_index::Find takes, so the kind
//     keeps the papers of the world and reads each one's hash. It is the whiteboard index's shape.
//   - device_occupancy::RegisterClaimBegan (the claims base tells the lane the interface took the claim, where the lane takes the
//     picture's baseline), Hooks::unchangedSinceOpen (the core asks after the capture whether the picture is the open's, so a read
//     with no stroke sends nothing) and Seen::NoInk, where the sheet asks for an explicit "nothing to send" outcome of capture.
//   - kBirthFrames = 8 where the sheet says "born in the last two frames": a paper resolves once its setRt ran or after
//     those frames (the deadline of a paper born with no index), and ValidateClaim therefore depends on the paper being known, where the sheet says validate does not depend on rt.
//   - The paper_stale red is `content_rev_off` on the clients (the revision gate off), where the sheet names `content_gate_open_off`,
//     which keeps the gate shut and cannot open it.
//   - The claim-ended backstop (ClaimEnded in the lane): a screen that closed with no quit and no forced exit still writes.

// The kind's number in the picture meta.
inline constexpr Kind kKind = 2;

// The paper's own render target, from the game's Blueprint (setRt: CreateRenderTarget2D(this, 210, 128, ...)).
inline constexpr uint32_t kWidth = 210;
inline constexpr uint32_t kHeight = 128;

// The paper's facts, the game's constant: 210 x 128 and the bound of its PNG, whatever the key (the selftest holds the PNG walk
// to them).
ObjectFacts ConstantFacts();

// Once at boot, from the lane's Install: the adapter, the claim class `draw_`, the claim lane. The dev knob
// `content_paper_kind_off` skips the registration of the kind (the drill's red).
void Install();

// Each game tick, from the lane's Tick.
void Tick(uint64_t nowMs);

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

// The world the papers named is gone.
void OnWorldChange();

// The one close function of the lane (see paper_drawable_lane.cpp): the paper's screen is closing on this peer. `why` names the
// path for the log. Called by the watch on `ui_paperDraw_C::quit` and by device_occupancy before it forces the interface out.
void OnClose(void* paper, const char* why);

// device_occupancy, at the rising edge of the interface that is `paper`'s screen, before its claim is asked: whether this peer's
// copy of the paper is behind the host's announced revision (GateBlocked, the whiteboard's pen-down gate, keyed by the paper).
// True: the lane has said why on screen, and the caller closes the screen; the copy lands by itself and the next open passes.
bool OpenRefused(void* paper);

namespace drill {
// [dev] What the paper drill reads: the paper a key names (null when this peer has none), the key a paper is known by, the
// claim key string of a key and back, and whether the host's view puts `slot`'s player within reach of the paper.
void* PaperOf(Key key);
bool KeyOf(void* paper, Key& out);
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap);
bool ParseClaimKey(const wchar_t* claimKey, Key& key);
bool InView(int slot, Key key);
}  // namespace drill

}  // namespace coop::object_content::paper_drawable
