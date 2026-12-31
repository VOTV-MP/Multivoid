// coop/props/bucket_pour.h -- a tipped bucket's pour is the host's: its splash and its cleaning.
//
// A water bucket (prop_bucket_C, the mop bucket under it) tipped while its mesh simulates, held in a player's grab, pours:
// 0.1 s after its tick lowers `height` it spawns one prop_sponge_bucketpour_C per 2 of the drop at its `pour` point, whatever
// the water holds. A blob that lands cleans the grime around it (cleanSponge), puts out fires and shorts a screen. A client's
// blobs never crossed, and the host's copy, moved by the client's rows, never poured. Now, on BucketPourAsk:
//   CLIENT -- a blob born near a bucket this client moves, after the copy lost water on its own (coop/props/bucket_own_water),
//             and not a host blob's copy (bound to an element by the next frame), is sent with its place and velocity and
//             removed here; one born with no such fall is removed and not sent.
//   HOST   -- judges it (the bucket in the sender's grab, the blob within 3 m of the host's copy, sixty a second, owed by
//             a fall the host grants or ahead of one as far as its water goes) and spawns it with that velocity. The water
//             is the level's to carry (coop/props/bucket_level_judge).
// The host's blobs cross to every peer as the host's own pours always have; their cleaning is the host's. Game thread.

#pragma once

namespace coop::net {
class Session;
struct BucketPourAskPayload;
}  // namespace coop::net

namespace coop::bucket_pour {

void Install(coop::net::Session* session);

// Settles the watch; CLIENT: sends the blobs born since the last frame.
void Tick();

void OnAsk(int senderSlot, const coop::net::BucketPourAskPayload& p);  // HOST

// The blobs asked and spawned, said at the session's end. CLIENT: asked and strays; HOST: spawned and refused.
struct Counts {
    unsigned asked = 0, spawned = 0, refused = 0, strays = 0;
};
unsigned StrayBlobs();  // CLIENT: blobs born with no fall of the copy's own, removed here (the drill's reading)
unsigned SpawnedBlobs();  // HOST: the clients' blobs spawned, and those refused (the drill's reading)
unsigned RefusedBlobs();
void OnDisconnect();

}  // namespace coop::bucket_pour
