// coop/dev/award_drill.h -- [dev] an award pays once per save, whoever completes it (coop/world/award_share).
// award_drill=achievement|advancement|save on the host and client 1; the host says the verdict `rig: VERDICT award`. The host
// names an entry that pays and that it has made no progress on; slot 1 completes it by the game's own progress calls.
//   achievement  the host must pay slot 1's claim once, with its table's award, and pay nothing when it then completes the
//                same entry itself (reds award_share_off: no claim is made; award_table_off: the claim is refused;
//                award_record_off: paid twice).
//   advancement  the same with an advancement.
//   save         after the pay the record's file must not hold the entry until the host saves its world, and must then; the
//                record is read again from it, and slot 1's second completion pays nothing (red award_save_off: no file, and it
//                pays again).

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::award_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::award_drill
