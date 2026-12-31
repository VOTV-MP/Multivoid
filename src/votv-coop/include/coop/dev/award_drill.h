// coop/dev/award_drill.h -- [dev] an award pays once per save, whoever completes it, and everyone reads who earned it
// (coop/world/award_share). award_drill=achievement|advancement|save|busy on the host and client 1; the host says the verdict
// `rig: VERDICT award`. The host names an entry that pays, that it has made no progress on and that its record's file does not
// hold; slot 1 completes it by the game's own progress calls.
//   achievement  the host must pay slot 1's claim once, with its table's award, and pay nothing when it then completes the
//                same entry itself (reds award_share_off: no claim is made; award_table_off: the claim is refused;
//                award_record_off: paid twice).
//   advancement  the same with an advancement.
//   save         after the pay the record's file must not hold the entry until the host saves its world, and must then, with
//                the set's record beside it; what is held of it is dropped, and slot 1's second completion pays nothing
//                (red award_save_off: no file, and it pays again).
//   busy         the record is held not answering; the host completes one entry and slot 1 another, both wait, the hold
//                ends, and each is on the list and paid once (red award_owed_off: what waited is dropped).
// Every pay arm wants slot 1 to have shown a line for each pay told. Each verdict falls on an event; a bound only says
// INVALID.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::award_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::award_drill
