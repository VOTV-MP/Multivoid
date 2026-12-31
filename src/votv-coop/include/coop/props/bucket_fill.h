// coop/props/bucket_fill.h -- water a client's carried bucket takes from standing water is the host's.
//
// A carried bucket's own tick fills it where it stands in water, on the machine that carries it; the host's row, written
// into that copy at its next tick (coop/props/bucket_pin), took the water back. Now, on BucketFillAsk, the client asks the
// host for the rise and keeps its own water until the answer, the host's row (coop/props/bucket_sync), comes. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bucket_fill {

// Cache the session.
void Install(coop::net::Session* session);

// CLIENT (coop/props/bucket_pin): `copy` took water on its own -- the game's own fill, which the host's row would overwrite
// at the copy's next tick. The rise is asked of the host, and the caller keeps the copy's own water (the pin skips its
// write) until the host's answer, its row, comes: that row ends the ask, whether the host took the fill or refused it. Only a
// further rise is asked again; a refused element waits 1 s before its next ask (doubling to 8 s on each refusal in a row),
// and an ask with no answer in 3 s is given up and the host's row kept. False when the copy is not a rising water bucket,
// it is waiting, or the ask could not go.
bool NoteLocalFill(void* copy);

// HOST: a client's BucketFillAsk (coop/dispatch/event_dispatch_prop_drive): water the sender's carried bucket took on its own.
// The host judges the level by the game's own fill rule on its own copy: upright, in a water volume, up to that water's
// surface less its bottom point, inside its maxHeight; and the sender's body within reach. A fill is written on the host's
// bucket, repainted and marked for a row; a refusal sends the host's row back to the sender, which ends its ask.
void OnFillAsk(int senderSlot, uint32_t eid, float level);

// CLIENT (coop/props/bucket_sync): the host's row of element `eid`, at `level`, was applied: it answers an open ask of it.
void FillAnswered(uint32_t eid, float level);

// Session end: the counts are said and the asks dropped.
void OnDisconnect();

}  // namespace coop::bucket_fill
