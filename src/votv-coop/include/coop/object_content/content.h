// coop/object_content/content.h -- the object-content lane: a picture changed on one peer (a whiteboard at pen-up, a
// paper, a printed photo) is, after the HOST judges it, the same on every peer; a joiner gets what the host shows. One
// lane, many kinds (content_adapter.h): this header is the lane's lifecycle and what a kind calls.
//
// The shape: a client sends its picture to the host on the Picture bulk type; the host's sink walks its structure and
// judges it, and APPLIES it to its own object, then re-captures that object with the game's own encoder and sends ITS
// copy to every other peer (a client's bytes are never relayed: a picture's decoder is the attack surface). The host
// numbers each object's picture with a REVISION; the claims base carries it on a free, so a peer that hears of a newer
// revision than it has applied keeps its pen-down off the object until the host's copy lands. A joiner's snapshot of
// the revisions at its save's cut says what it is owed. MTA's element data is the precedent for the host as judge
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2715-2790); the divergence is that the host sends its
// re-encode, not the client's value.
//
// Game thread unless a member says otherwise.

#pragma once

#include "coop/object_content/content_adapter.h"
#include "coop/session/subsystems.h"  // DisconnectEdge

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::object_content {

// ---- the lane's lifecycle ----

// Once at boot: the Picture type's sink, the free-revision listener, the save-written snapshot. Before any session starts.
void Install(coop::net::Session* session);

// The un-gated boot selftest of the lane's pure parts (the PNG walk, the revision tables), once per process.
bool RunSelftest();

// Each game tick, after the bulk transfer's: strikes, the writes armed on this peer, the host's fan-out and send sets,
// the copies a client holds.
void Tick();

// HOST: slot `slot`'s world is ready and the claim table has been replayed to it: announce every revision newer than its
// save's snapshot, and queue those objects' pictures.
void OnPeerWorldReady(int slot);

// HOST: the revisions as they stand at the cut of slot `slot`'s world (the live capture), or, when the join falls to the
// stale fallback, as they stood at the host's last disk save.
void CaptureJoinSnapshot(int slot);
void NoteStaleJoin(int slot);

// HOST: slot `slot` left: its send set, its snapshot and its strikes go.
void OnPeerLeft(int slot);

// The session ended: every table clears. On LastPeerLeft the host keeps its boards; the departed peers' pacing and strike
// counts go.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// ---- what a kind calls ----

// The host's revision of the object's picture; 0 until the host has applied one this session. Any role.
uint32_t RevisionOf(Kind kind, Key key);

// This peer drew on the object and has stopped: capture it after `kDebounceMs` and the settle, and send it to the host (the
// host's own picture is applied where it was drawn, and fanned out). A second call re-arms. `immediate` skips the debounce
// (the host asked this peer to finish). The kind's Hooks::onSendEnd tells it the send ended.
void ArmWrite(Kind kind, Key key, bool immediate);
// The holder drew again before the debounce ended.
void CancelWrite(Kind kind, Key key);
// Whether a write of the object is armed, settling or in flight.
bool WriteBusy(Kind kind, Key key);

// Whether a pen-down on the object must wait: this peer has heard of a newer revision than it has applied (the host's
// copy is still coming). False for an object it has heard of none.
bool GateBlocked(Kind kind, Key key);

// The kind's local canvas on the object ended: a copy held for it applies now.
void OnCanvasClosed(Kind kind, Key key);

// The kind's registry learned the object `key` names (it resolves now, as a birth of its class need not tell): a copy held
// for want of the object lands on the next tick. Sets a flag only; safe from inside the kind's own resolve.
void OnObjectKnown(Kind kind, Key key);

// The kind's object is gone (destroyed): a copy held for it is dropped without opening its gate, and what this peer heard
// of it is forgotten. Game thread.
void OnObjectGone(Kind kind, Key key);

// HOST: queue the host's picture of the object for slot `slot`: the answer to a refused picture, and to the loser of a claim.
void QueueBoardTo(int slot, Kind kind, Key key);

// The trailing debounce of a write, and the frames its capture waits after it for the render thread to settle.
inline constexpr uint32_t kDebounceMs = 600;
inline constexpr int kSettleFrames = 5;

}  // namespace coop::object_content
