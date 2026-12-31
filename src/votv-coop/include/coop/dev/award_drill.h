// coop/dev/award_drill.h -- [dev] an award pays once per save, whoever completes it, and everyone reads who earned it
// (coop/world/award_share). award_drill=achievement|advancement|save|busy on the host and client 1; the host says the verdict
// `rig: VERDICT award`. The host names an entry that pays and is not on its record's file; slot 1 completes it by the game's
// own progress calls. Every arm wants a line on slot 1 for each pay told, and the last one right and shown there and on the
// host. Each verdict falls on an event; a bound only says INVALID.
//   achievement  slot 1's claim is paid once, the table's award; the host's own completion then pays nothing (reds
//                award_share_off: no claim; award_record_off: paid twice).
//   advancement  the same (red award_table_off: the claim is refused).
//   save         the record's file holds the entry only once the world is saved, with the set's record beside it; what is
//                held is dropped, and slot 1's second completion pays nothing (red award_save_off: it pays again).
//   busy         while the record does not answer, the host completes one entry and slot 1 another; both wait, then each is
//                listed and paid once (red award_owed_off: what waited is dropped).

#pragma once

// The achievement arm earns nothing. data.sav is this PC's own profile, so it takes only an achievement already completed
// there, opens it, completes it again in the same tick and puts its flag and progress number back: the list ends as it
// began. The game's progress call writes data.sav only when asked to autosave an entry already completed, and these calls
// ask no autosave. The host's pay of the claim does add to the profile's lifetime points statistic, as any points drill
// does. The other arms use advancements, which live in the test save.

namespace coop::net { class Session; }

namespace coop::dev::award_drill {

void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::award_drill
