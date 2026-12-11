// coop/object_content/kinds/window_grime.h -- the bay window's picture, kind 3 of the object-content lane: the SNAPSHOT of the window's
// draw stream (coop/interactables/window_draw_stream). The stream carries every draw as an event; this carries the window as it stands, with
// the stream position it reflects in the picture's revision, to a peer that has to be brought up to date: a joiner at its world-ready edge,
// and a client that saw a gap in the stream and asked.
//
// HOST ONLY. Only the host sends it (directions: host to client), so a client's copy of this kind is refused at the host's admit. The host
// captures the picture fresh for every send, with the game's own getCode encoding (a JPEG), and reads the stream's seq in the same step; the
// lane never serves it from a cache. The client's apply draws the decoded picture into the window's own Canvas session, never through
// setCode, and the stream is told which position it landed on.

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstdint>
#include <functional>

namespace coop::object_content::window_grime {

// The kind's number in the picture meta.
inline constexpr Kind kKind = 3;

// Once at boot, from the lane's Install: the adapter.
void Install();

// Each game tick, from the lane's Tick (a client): a picture the lane holds for an open canvas lands when the window's session closes.
void Tick(uint64_t nowMs);

// HOST: slot `slot` is world-ready: its picture of the window is owed it, always (it carries the stream position the joiner's held draws
// are measured against).
void OnPeerWorldReady(int slot);

// HOST: slot `slot` asks for the window's picture (a gap in its stream): queued to it alone, at most one in kWantGapMs per slot, the rest dropped and counted.
void OnWant(int slot, uint64_t key);

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace coop::object_content::window_grime
