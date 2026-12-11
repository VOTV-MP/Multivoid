// coop/object_content/kinds/custom_picture_names.h -- a custom picture's choice is the host's, by its file name. (The
// namespace is the kind's, coop::object_content::custom_picture; the host's picture table, PictureId, is custom_picture_rows.cpp.)
//
// A picture frame (prop_picture_h_C and its sizes), a held poster (prop_poster_C), a held custom rug (prop_rug_c_C) and a
// flag (prop_flag_C) take a custom picture from the picker, whose pick (intComs_texturePickerApply) sets the piece's
// `filename` and paints it on the picker's machine alone. The name is a prop_act state family (coop/props/prop_act_families,
// PropActFamily::PictureName, state kind 18): a client's pick is cancelled at the apply's entry and asked of the host, which
// judges it (a living sender, its reach of the piece, a picture the host shows), writes its own piece and paints it with the
// piece's own function inside the asker's feedback scope; the paint's POST tells every client. The host's own pick goes the same way.
// A joiner takes each name in the join snapshot, a copy born with a name takes it at the engine's birth drain, a copy not bound
// yet holds it (coop/props/prop_act_state). A refused ask is answered with the host's name. The name is the host's: the picture
// it stands for crosses as bytes by the custom picture kind (custom_picture.h). Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
}

namespace coop::object_content::custom_picture {

// Keep the session and declare the record field the name owns on every peer. Idempotent.
void Install(coop::net::Session* session);

// Session end: the counts are said and cleared.
void OnDisconnect();

// What the lane has done this session, which the [dev] picture drill reads for its events. A read. Receipts and replies are the
// engine's (coop/props/prop_act_host: AnsweredFor, TallyOf); these are the family's own.
struct Counts {
    uint32_t taken = 0;          // HOST: an ask that wrote its piece
    uint32_t refusedArg = 0;     // HOST: the judge refused an ask's shape or a prefix no row of the piece's list has
    uint32_t refusedRule = 0;    // HOST: the judge refused a piece that is of no picture list
    uint32_t refusedUnread = 0;  // HOST: the piece's own paint left its name as it was
    uint32_t asked = 0;          // CLIENT: a pick cancelled here and asked of the host
    uint32_t ownRefused = 0;     // CLIENT: a pick of a picture of its own folder, refused here (the hint said, nothing asked)
    uint32_t shown = 0;          // CLIENT: a host's name painted on a copy
    uint32_t held = 0;           // CLIENT: names held for copies not bound yet
};
Counts Read();

}  // namespace coop::object_content::custom_picture
