// coop/props/trash_collect_sync.h -- a thing held that no other peer has heard of, and the chip piles' seams.
//
// A prop can be born and gripped in one frame with Key == None, because its BP UCS has not minted a NewGuid yet (the
// host's own take from a trash stack makes one so), so the held-prop pose stream would name it by key 'None' and the
// Init POST broadcast would skip it. The game's BP->BP calls go through ProcessInternal, past our ProcessEvent detour, so
// detection happens where the held state is visible: the new-held edge of the local streams, which resolves
// grabbing_actor every tick. From the mint onward the pose stream carries it, and PropRelease/PropDestroy unwind it like
// any held prop. The chip piles' grab and re-pile seam and the use-press family are installed here too.

#pragma once

#include "ue_wrap/core/types.h"  // FVector (the hard throw's launch direction)

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::trash_collect_sync {

// Install. Caches `session` (re-cached every call for reconnect) and arms two seams, each
// idempotent and retried on later calls until its class resolves. First, a POST Func patch on
// BeginDeferredActorSpawnFromClass: that is the deterministic clump-to-pile converter, and it
// is a Func patch because the clump's own spawn is EX_CallMath and invisible to ProcessEvent.
// Second, the InpActEvt_use family -- the client-grab bridge, the use-deny suppressors and the
// hard-throw bridge -- which lives in trash_use_intercept and is a PRE INTERCEPTOR, not an
// observer: it returns true to CANCEL the native use on a client grab or throw. Call from the
// world-gated subsystem install. Game thread.
void Install(coop::net::Session* session);

// Game thread. If `heldActor` is a live, UNKEYED (Key=None) Aprop_C, force-mint a stable Key on
// it and broadcast a PropSpawn under that Key, so peers spawn a mirror the held-pose stream can
// then drive into the collector's hands. Returns true iff it minted and broadcast.
//
// The gate is IsKeyedInteractable, so the non-Aprop_C chipPile, trashBitsPile and garbageClump
// DO pass and ARE broadcast; crash safety lives on the RECEIVER, which spawns them physics-free
// (GetStaticMesh returns null for a non-Aprop_C) and drives them kinematically. Resolving their
// real mesh and physics-driving a self-morphing actor is a use-after-free.
//
// A no-op (false) for: a null or dead actor; anything that is not a keyed interactable at all;
// an actor that is both keyed AND already tracker-known, since the pose stream alone mirrors it
// -- "has a key" is not "the peer has it", and a keyed-but-untracked prop IS expressed; a
// kerfur, whose lane is KerfurConvert; the host-authoritative garbageClump on a client, which
// trash_channel owns through the grabbed pile's eid; a pending sweep candidate; and anything at
// all before quiescence. Idempotent: once minted the Key is non-None, so a repeat returns false.
bool EnsureHeldItemBroadcast(void* heldActor, coop::net::Session* session);

// Drop the cached session (full session teardown / aggregate disconnect). The trash entity ctx
// map is cleared separately by trash_channel::OnDisconnect.
void OnDisconnect();

// TEST-ONLY (VOTVCOOP_RUN_GRAB_INTENT_TEST): send a GrabIntent{eid} from THIS client to the
// host, using the cached client session. Exercises the full client->host wire, the host's
// OnGrabIntent and the puppet hand-drive without the client suppress-native / collision path.
// No-op if the session is not a running client. Returns true iff sent. Game thread.
bool DebugSendGrabIntent(uint32_t eid);

// TEST-ONLY: send a ThrowIntent{eid} from THIS client -- the throw fallback for when the real
// InpActEvt_use toggle cannot be driven. No-op if not a running client. Returns true iff sent.
// Game thread.
bool DebugSendThrowIntent(uint32_t eid);

// TEST-ONLY: the hard throw, the LMB shape: a ThrowIntent{eid, kHardThrow, dir} from THIS client,
// so a drill can put a clump into a real arc. `dir` is the unit launch direction. Game thread.
bool DebugSendHardThrowIntent(uint32_t eid, const ue_wrap::FVector& dir);

}  // namespace coop::trash_collect_sync
