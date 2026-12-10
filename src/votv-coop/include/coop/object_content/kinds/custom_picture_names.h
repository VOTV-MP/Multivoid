// coop/object_content/kinds/custom_picture_names.h -- a custom picture's choice is the host's, by its file name. (The
// namespace is the kind's, coop::object_content::custom_picture; the host's picture table, PictureId, is custom_picture_rows.cpp.)
//
// A picture frame (prop_picture_h_C and its sizes), a held poster (prop_poster_C), a held custom rug (prop_rug_c_C) and a
// flag (prop_flag_C) take a custom picture from the picker, whose pick (intComs_texturePickerApply) sets the piece's
// `filename` and paints it on the picker's machine alone. Here a client's pick is cancelled at the apply's entry and asked of
// the host (PictureAsk: the piece's element id and the name, never the picture). The host queues a sender's asks at a
// bounded rate, judges each (a living sender, its reach of the piece), writes its own piece's name and paints it with the
// piece's own function inside the asker's feedback scope, and the name goes to every client (PictureState). The host's own
// pick goes the same way. A refusal is answered with the host's name to the asker alone. A client paints the host's name,
// holding it for a copy not bound yet. A joiner's copies take their names with their records (the prop lane's), whose
// `filename` field is this lane's (prop_record_claims): a client's record never writes it on the host. The name is the host's:
// the picture it stands for crosses as bytes by the custom picture kind (custom_picture.h). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct CustomPicturePayload;
}  // namespace coop::net

namespace coop::object_content::custom_picture {

// Keep the session, register the watches on each piece's picker apply and declare the record field. Idempotent.
void Install(coop::net::Session* session);

// Settles the watches and says whether they are live; on the host serves each sender's queued asks. Per frame.
void Tick();

// HOST: a client's ask, its length and fields checked by the dispatcher. Queued; Tick judges it.
void OnAsk(int senderSlot, const coop::net::CustomPicturePayload& p);

// CLIENT: the host's name for a piece, its length and fields checked by the dispatcher.
void OnState(const coop::net::CustomPicturePayload& p);

// CLIENT (coop/props/remote_prop): a prop copy was bound to element id `eid`; a name held for it is applied.
void OnBound(uint32_t eid, void* actor);

// CLIENT: the world changed under the session: the names held for the old one go.
void OnClientWorldReady();

// Session end: the counts are said and cleared.
void OnDisconnect();

// What the lane has done this session, which the [dev] picture drill reads for its events. A read.
struct Counts {
    uint32_t landed = 0;    // HOST: a pick of its own copy (its own or a client's asked one), its name sent on
    uint32_t received = 0;  // HOST: an ask taken off the wire into its sender's queue
    uint32_t taken = 0;     // HOST: an ask that wrote its piece
    uint32_t refused = 0;   // HOST: an ask refused
    uint32_t answered = 0;  // HOST: a name sent to one asker alone, after a refusal
    uint32_t asked = 0;     // CLIENT: a pick cancelled here and asked of the host
    uint32_t shown = 0;     // CLIENT: a host's name painted on a copy
    uint32_t held = 0;      // CLIENT: names held for copies not bound yet
    uint32_t ownRefused = 0;  // CLIENT: a pick of a picture of its own folder, refused here (the hint said, nothing asked)
};
Counts Read();

}  // namespace coop::object_content::custom_picture
